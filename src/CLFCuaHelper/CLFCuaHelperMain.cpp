// CLFCuaHelperMain.cpp — C-low 可运行 helper 协议循环
// 主循环 stdin/stdout 匿名管道二进制帧；控制线程处理 cancel/BUSY，单个异步 worker
// 执行输入（取消旗标中途停发+有界 UP/KeyUp 释放）；支持 hello/list_windows/shutdown、
// 截图（私有临时目录落盘）与窗口定向输入。启动即设 Per-Monitor DPI awareness v2。

#include <io.h>
#include <fcntl.h>
#include <cstring>
#include <cstdio>
#include <atomic>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <optional>
#include <thread>
#include <string>
#include <vector>

#include "CLFComputerUse/CLFCuaProtocol.hpp"
#include "CLFCuaHelper/CLFCuaHelperCore.hpp"
#include "CLFCuaHelper/CLFCuaInputPlan.hpp"
#include "CLFCuaHelper/CLFCuaTempStorage.hpp"
#include "CLFCuaHelper/CLFCuaWin32Capture.hpp"
#include "CLFCuaHelper/CLFCuaWin32Input.hpp"
#include "CLFCuaHelper/CLFCuaWin32Windows.hpp"

using namespace CLF::CLFCua;

namespace {
constexpr const char* kHelperVersion = "cua-helper-0.1-c-low";
std::mutex g_outMutex;
std::atomic_bool g_cancelFlag{false};

void enablePerMonitorDpiV2() {
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (DPI_AWARENESS_CONTEXT)-4。
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) return;
    const auto setContext = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (setContext) {
        (void)setContext(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4)));
    }
}

bool inputDesktopLocked() {
    HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    const bool locked = desk == nullptr;
    if (desk) CloseDesktop(desk);
    return locked;
}

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n,
                        nullptr, nullptr);
    return out;
}

bool writeAll(const std::vector<std::uint8_t>& bytes) {
    std::lock_guard<std::mutex> lock(g_outMutex);
    return std::fwrite(bytes.data(), 1, bytes.size(), stdout) == bytes.size() && std::fflush(stdout) == 0;
}

bool sendOk(std::uint64_t id, const nlohmann::json& result) {
    std::vector<std::uint8_t> out; std::string err;
    return encodeResponseOk(id, result, out, err) && writeAll(out);
}

bool sendError(std::uint64_t id, const char* code, const std::string& message = {}) {
    CLFCuaError e{code, message, false, false, std::nullopt};
    std::vector<std::uint8_t> out; std::string err;
    return encodeResponseError(id, e, out, err) && writeAll(out);
}
bool sendInputFailure(std::uint64_t id, const CLFCuaSendOutcome& outcome, bool utf16Units = false) {
    CLFCuaError e{outcome.m_cancelled ? "CUA_CANCELLED" :
                  (outcome.m_timedOut ? "CUA_TIMEOUT" : "CUA_INPUT_FAILED"), {}, false, false, std::nullopt};
    // SendMessageTimeout 超时：目标可能随后仍处理已排队的消息；即使尚无成功事件也不宣称未送达。
    e.m_uncertain = outcome.m_timedOut || outcome.m_cancelled;
    if (outcome.m_processed > 0) {
        e.m_dispatched = true;
        e.m_uncertain = true;   // 已处理部分事件后失败：不可宣称全成，也不可自动重试
        if (utf16Units) e.m_sentUtf16Units = outcome.m_processed;
    }
    std::vector<std::uint8_t> out; std::string err;
    return encodeResponseError(id, e, out, err) && writeAll(out);
}

// TypeText/PressKey 的 window_id 是顶层窗口；WM_CHAR/WM_KEYDOWN 必须投给该窗口线程
// 当前持有焦点的后代控件（例如记事本/WinForms 的 EDIT）。仅接受 root 自身或其子窗口，
// 拒绝同线程其他无关窗口；无可用焦点时回退 root（兼容直接收键的测试窗口）。
HWND keyboardMessageTarget(HWND root) {
    if (root == nullptr || !IsWindow(root)) return root;
    DWORD pid = 0;
    const DWORD threadId = GetWindowThreadProcessId(root, &pid);
    if (threadId == 0) return root;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!GetGUIThreadInfo(threadId, &info)) return root;
    const HWND focus = info.hwndFocus;
    if (focus == nullptr || !IsWindow(focus)) return root;
    if (focus == root || IsChild(root, focus)) return focus;
    return root;
}

bool boolTrue(const nlohmann::json& p, const char* key) {
    auto it = p.find(key); return it != p.end() && it->is_boolean() && it->get<bool>();
}

std::optional<HWND> readHwnd(const nlohmann::json& p) {
    auto it = p.find("window_id");
    if (it == p.end() || !it->is_string()) return std::nullopt;
    const std::string id = it->get<std::string>();
    const std::wstring wide(id.begin(), id.end());
    auto parsed = parseWindowId(wide);
    if (!parsed || !IsWindow(reinterpret_cast<HWND>(*parsed))) return std::nullopt;
    return reinterpret_cast<HWND>(*parsed);
}

std::string safeStatus(CLFCuaCaptureStatus s) {
    switch (s) {
    case CLFCuaCaptureStatus::TooLarge: return "CUA_CAPTURE_TOO_LARGE";
    default: return "CUA_CAPTURE_FAILED";
    }
}

bool hasOnlyKeys(const nlohmann::json& p, std::initializer_list<const char*> allowed) {
    for (auto it = p.begin(); it != p.end(); ++it) {
        bool found = false;
        for (const char* key : allowed) {
            if (it.key() == key) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}

bool readIntValue(const nlohmann::json& value, int& out) {
    if (value.is_number_unsigned()) {
        const auto v = value.get<std::uint64_t>();
        if (v > static_cast<std::uint64_t>((std::numeric_limits<int>::max)())) return false;
        out = static_cast<int>(v);
        return true;
    }
    if (value.is_number_integer()) {
        const auto v = value.get<std::int64_t>();
        if (v < static_cast<std::int64_t>((std::numeric_limits<int>::min)()) ||
            v > static_cast<std::int64_t>((std::numeric_limits<int>::max)())) return false;
        out = static_cast<int>(v);
        return true;
    }
    return false;
}

bool readIntField(const nlohmann::json& p, const char* key, int& out) {
    auto it = p.find(key);
    return it != p.end() && readIntValue(*it, out);
}

// 返回 false 表示 stdout 写失败或 shutdown 应退出；outExit 表示正常 exit 标志。
bool dispatch(const CLFCuaFrame& f, const std::wstring& tempDir, bool& shutdown,
              const std::atomic_bool* cancel = nullptr) {
    const auto& p = f.m_params;
    const auto id = f.m_id;
    switch (f.m_method) {
    case CLFCuaMethod::Hello: {
        if (!p.empty()) return sendError(id, "CUA_INVALID_PARAMS", "hello params must be empty");
        const bool locked = inputDesktopLocked();
        nlohmann::json methods = nlohmann::json::array({"hello","list_windows","screenshot","click",
            "scroll","type_text","press_key","shutdown","cancel"});
        nlohmann::json result{{"protocolVersion", kProtocolVersion}, {"helperVersion", kHelperVersion},
            {"platform", "windows"}, {"input_routes", nlohmann::json::array({"window_messages"})},
            {"methods", methods}, {"coordinate_space", "screenshot_pixels"}, {"session_locked", locked}};
        std::string err;
        if (!validateHelloResult(result, err)) return sendError(id, "CUA_INTERNAL", "bad hello shape");
        return sendOk(id, result);
    }
    case CLFCuaMethod::ListWindows: {
        if (!p.empty()) return sendError(id, "CUA_INVALID_PARAMS", "list_windows params must be empty");
        nlohmann::json wins = nlohmann::json::array();
        for (const auto& w : listTopLevelWindows()) {
            wins.push_back({{"window_id", utf8(formatWindowId(w.m_hwnd))}, {"pid", w.m_pid},
                            {"title", utf8(w.m_title)}, {"app", utf8(w.m_app)},
                            {"client_width", w.m_clientWidth},
                            {"client_height", w.m_clientHeight},
                            {"minimized", w.m_minimized}});
        }
        const nlohmann::json environment{{"platform", "windows"},
                                          {"input_routes", nlohmann::json::array({"window_messages"})},
                                          {"session_locked", inputDesktopLocked()}};
        return sendOk(id, nlohmann::json{{"environment", environment}, {"windows", std::move(wins)}});
    }
    case CLFCuaMethod::Shutdown:
        if (!p.empty()) return sendError(id, "CUA_INVALID_PARAMS", "shutdown params must be empty");
        if (!sendOk(id, nlohmann::json{{"status", "bye"}})) return false;
        shutdown = true;
        return true;
    case CLFCuaMethod::Cancel:
        // cancel 帧由主循环在途处理；此分支仅供直接 dispatch 的已结算语义。
        return sendOk(id, nlohmann::json{{"accepted", false}, {"reason", "already_settled"}});
    case CLFCuaMethod::Click: {
        if (!hasOnlyKeys(p, {"window_id", "x", "y", "button", "count"}))
            return sendError(id, "CUA_INPUT_UNSUPPORTED", "unexpected field");
        auto hwnd = readHwnd(p); if (!hwnd) return sendError(id, "CUA_INVALID_PARAMS", "window_id");
        int x = 0, y = 0;
        if (!readIntField(p, "x", x) || !readIntField(p, "y", y))
            return sendError(id, "CUA_INVALID_PARAMS", "x/y");
        std::string button = "left";
        if (p.contains("button")) {
            if (!p["button"].is_string()) return sendError(id, "CUA_INVALID_PARAMS", "button");
            button = p["button"].get<std::string>();
        }
        int count = 1;
        if (p.contains("count") && !readIntField(p, "count", count))
            return sendError(id, "CUA_INVALID_PARAMS", "count");
        CLFMouseButton b = button == "right" ? CLFMouseButton::Right : button == "middle" ?
            CLFMouseButton::Middle : button == "left" ? CLFMouseButton::Left : CLFMouseButton::Left;
        if (button != "left" && button != "right" && button != "middle")
            return sendError(id, "CUA_INPUT_UNSUPPORTED", "button");
        // 截图/坐标基于已确认 root 客户区；命中 root 后代时用叶窗口客户坐标投递。
        const auto leaf = hitTestDescendant(*hwnd, x, y);
        if (!leaf) return sendError(id, "CUA_INVALID_PARAMS", "point outside root client");
        const auto plan = planClick(b, count, leaf->m_x, leaf->m_y);
        if (!plan.ok()) return sendError(id, "CUA_INPUT_UNSUPPORTED", "click params");
        const auto out = sendInputMessagesBounded(reinterpret_cast<HWND>(leaf->m_hwnd), plan.m_messages, kEventTimeoutMs, cancel);
        if (!out.m_ok) {
            // 已发出部分事件后才失败：在单事件上限内尽量重发计划中的最终 up 释放。
            if (out.m_processed > 0 && !plan.m_messages.empty()) {
                const auto& last = plan.m_messages.back();
                if (last.m_message == CLFWinMessage::LeftButtonUp ||
                    last.m_message == CLFWinMessage::RightButtonUp ||
                    last.m_message == CLFWinMessage::MiddleButtonUp) {
                    (void)sendInputMessagesBounded(reinterpret_cast<HWND>(leaf->m_hwnd), {last}, kEventTimeoutMs);
                }
            }
            return sendInputFailure(id, out);
        }
        return sendOk(id, nlohmann::json{{"status", "ok"}, {"processed", out.m_processed}});
    }
    case CLFCuaMethod::Scroll: {
        if (!hasOnlyKeys(p, {"window_id", "delta_x", "delta_y", "screen_x", "screen_y"}))
            return sendError(id, "CUA_INPUT_UNSUPPORTED", "unexpected field");
        auto hwnd = readHwnd(p); if (!hwnd) return sendError(id, "CUA_INVALID_PARAMS", "window_id");
        int deltaX = 0, deltaY = 0, screenX = 0, screenY = 0;
        if (!readIntField(p, "delta_x", deltaX) || !readIntField(p, "delta_y", deltaY) ||
            !readIntField(p, "screen_x", screenX) || !readIntField(p, "screen_y", screenY))
            return sendError(id, "CUA_INVALID_PARAMS", "scroll");
        POINT rootPoint{screenX, screenY};
        if (!ScreenToClient(*hwnd, &rootPoint)) return sendError(id, "CUA_INVALID_PARAMS", "screen point");
        const auto leaf = hitTestDescendant(*hwnd, rootPoint.x, rootPoint.y);
        if (!leaf) return sendError(id, "CUA_INVALID_PARAMS", "point outside root client");
        const auto plan = planScroll(deltaX, deltaY, screenX, screenY);
        if (!plan.ok()) return sendError(id, "CUA_INPUT_UNSUPPORTED", "scroll params");
        const auto out = sendInputMessagesBounded(reinterpret_cast<HWND>(leaf->m_hwnd), plan.m_messages, kEventTimeoutMs, cancel);
        if (!out.m_ok) return sendInputFailure(id, out);
        return sendOk(id, nlohmann::json{{"status", "ok"}, {"processed", out.m_processed}});
    }
    case CLFCuaMethod::TypeText: {
        if (!hasOnlyKeys(p, {"window_id", "text"}))
            return sendError(id, "CUA_INPUT_UNSUPPORTED", "unexpected field");
        auto hwnd = readHwnd(p); if (!hwnd) return sendError(id, "CUA_INVALID_PARAMS", "window_id");
        if (!p.contains("text") || !p["text"].is_string())
            return sendError(id, "CUA_INVALID_PARAMS", "text");
        const auto plan = planTypeText(p["text"].get<std::string>());
        if (!plan.ok()) return sendError(id, "CUA_INPUT_UNSUPPORTED", "text must be BMP printable");
        const HWND target = keyboardMessageTarget(*hwnd);
        const auto out = sendInputMessagesBounded(target, plan.m_messages, kEventTimeoutMs, cancel);
        if (!out.m_ok) return sendInputFailure(id, out, true);
        return sendOk(id, nlohmann::json{{"status", "ok"}, {"sent_utf16_units", out.m_processed}});
    }
    case CLFCuaMethod::PressKey: {
        if (!hasOnlyKeys(p, {"window_id", "key"}))
            return sendError(id, "CUA_INPUT_UNSUPPORTED", "unexpected field");
        auto hwnd = readHwnd(p); if (!hwnd) return sendError(id, "CUA_INVALID_PARAMS", "window_id");
        if (!p.contains("key") || !p["key"].is_string())
            return sendError(id, "CUA_INVALID_PARAMS", "key");
        const std::string keyName = p["key"].get<std::string>();
        const auto plan = planPressKey(keyName);
        if (!plan.ok()) return sendError(id, "CUA_INPUT_UNSUPPORTED", "single whitelisted key only");
        const HWND target = keyboardMessageTarget(*hwnd);
        auto messages = plan.m_messages;
        // WM_KEYDOWN alone does not translate into text in EDIT/RichEdit without the
        // system message loop for this target. Add the character between down/up.
        if (const auto ch = pressKeyCharUnit(keyName); ch && messages.size() >= 2)
            messages.insert(messages.begin() + 1, {CLFWinMessage::Char, *ch, 0});
        const auto out = sendInputMessagesBounded(target, messages, kEventTimeoutMs, cancel);
        if (!out.m_ok) {
            // down 已成功而 up 失败/超时：在单事件上限内再尝试一次最终 KeyUp 释放。
            if (out.m_processed > 0 && !messages.empty() &&
                messages.back().m_message == CLFWinMessage::KeyUp) {
                (void)sendInputMessagesBounded(target, {messages.back()}, kEventTimeoutMs);
            }
            return sendInputFailure(id, out);
        }
        return sendOk(id, nlohmann::json{{"status", "ok"}, {"processed", out.m_processed}});
    }
    case CLFCuaMethod::Screenshot: {
        if (!hasOnlyKeys(p, {"window_id", "file_name"}))
            return sendError(id, "CUA_INVALID_PARAMS", "unexpected field");
        auto hwnd = readHwnd(p); if (!hwnd) return sendError(id, "CUA_INVALID_PARAMS", "window_id");
        if (!p.contains("file_name") || !p["file_name"].is_string())
            return sendError(id, "CUA_INVALID_PARAMS", "file_name");
        const auto name = p["file_name"].get<std::string>();
        const std::wstring leaf(name.begin(), name.end());
        if (!CLFCuaTempStorage::isSafeLeafName(leaf))
            return sendError(id, "CUA_INVALID_PARAMS", "unsafe file_name");
        const auto shot = captureClientPngBounded(*hwnd);
        if (!shot.ok()) return sendError(id, safeStatus(shot.m_status).c_str());
        std::wstring path;
        if (tempDir.empty() || !CLFCuaTempStorage::writeNewFile(tempDir, leaf, shot.m_png, path))
            return sendError(id, "CUA_CAPTURE_FAILED", "temp write");
        RECT clientRect{};
        GetClientRect(*hwnd, &clientRect);
        UINT dpi = GetDpiForWindow(*hwnd);
        if (dpi == 0) dpi = 96;
        return sendOk(id, nlohmann::json{{"path", utf8(path)}, {"mime", "image/png"},
            {"size", shot.m_png.size()}, {"source_width", shot.m_sourceWidth},
            {"source_height", shot.m_sourceHeight}, {"width", shot.m_width},
            {"height", shot.m_height},
            {"client_width", static_cast<int>(clientRect.right - clientRect.left)},
            {"client_height", static_cast<int>(clientRect.bottom - clientRect.top)},
            {"dpi", static_cast<int>(dpi)}, {"scaled", shot.m_scaled}});
    }
    }
    return sendError(id, "CUA_INTERNAL", "unknown dispatch");
}
} // namespace

int main() {
    enablePerMonitorDpiV2();
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    namespace fs = std::filesystem;
    fs::path tempDir;
    std::error_code ec;
    const auto root = CLFCuaTempStorage::defaultRoot();
    if (!root.empty()) {
        fs::create_directories(root, ec);
        std::wstring created;
        if (CLFCuaTempStorage::createPrivateDir(root, GetCurrentProcessId(),
                                                CLFCuaTempStorage::generateNonce(), created))
            tempDir = created;
        std::size_t removedOrphans = 0;
        CLFCuaTempStorage::cleanupOrphans(root, GetCurrentProcessId(), removedOrphans);
    }
    bool shutdown = false;
    std::thread worker;
    std::atomic_bool workerDone{true};
    std::uint64_t activeTarget = 0;
    auto joinFinished = [&]() {
        if (worker.joinable() && workerDone.load()) {
            worker.join();
            activeTarget = 0;
            g_cancelFlag.store(false);
        }
    };
    while (!shutdown) {
        std::uint32_t header = 0;
        if (std::fread(&header, 1, 4, stdin) != 4) break;
        if (header == 0 || header > kMaxRequestBytes) break;
        std::vector<char> frame(4 + header);
        std::memcpy(frame.data(), &header, 4);
        if (std::fread(frame.data() + 4, 1, header, stdin) != header) break;
        const auto decoded = decodeFrame(std::string_view(frame.data(), frame.size()));
        if (decoded.m_status != CLFDecodeStatus::Ok || decoded.m_frame.m_isResponse) break;
        const auto& frameIn = decoded.m_frame;
        if (frameIn.m_method == CLFCuaMethod::Cancel) {
            const auto target = frameIn.m_params.value("target_id", std::uint64_t{0});
            if (activeTarget != 0 && target == activeTarget && !workerDone.load()) {
                g_cancelFlag.store(true, std::memory_order_release);
                if (!sendOk(frameIn.m_id, nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}})) break;
            } else {
                joinFinished();
                if (!sendOk(frameIn.m_id, nlohmann::json{{"accepted", false}, {"reason", "already_settled"}})) break;
            }
            continue;
        }
        if (activeTarget != 0 && !workerDone.load()) {
            for (int i = 0; i < 20 && !workerDone.load(); ++i) Sleep(1);
        }
        joinFinished();
        const bool asyncInput = frameIn.m_method == CLFCuaMethod::Click ||
            frameIn.m_method == CLFCuaMethod::Scroll || frameIn.m_method == CLFCuaMethod::TypeText ||
            frameIn.m_method == CLFCuaMethod::PressKey;
        if (activeTarget != 0) {
            if (!sendError(frameIn.m_id, "CUA_BUSY")) break;
            continue;
        }
        if (asyncInput) {
            g_cancelFlag.store(false);
            activeTarget = frameIn.m_id;
            workerDone.store(false);
            const CLFCuaFrame frameCopy = frameIn;
            const std::wstring dirCopy = tempDir.wstring();
            worker = std::thread([frameCopy, dirCopy, &workerDone]() mutable {
                bool stop = false;
                dispatch(frameCopy, dirCopy, stop, &g_cancelFlag);
                workerDone.store(true);
            });
            continue;
        }
        if (!dispatch(frameIn, tempDir.wstring(), shutdown)) break;
    }
    g_cancelFlag.store(true);
    if (worker.joinable()) worker.join();
    joinFinished();
    if (!tempDir.empty()) CLFCuaTempStorage::cleanupDirectory(tempDir.wstring());
    return 0;
}
