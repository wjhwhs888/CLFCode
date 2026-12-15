// qa_CLFComputerUseManager.cpp — CUA Manager 首切片：生命周期/gate/快照（FakeBackend/Clock）
// 本切片覆盖 MG-01/02/03 的核心状态机、MG-14/15/17 的 generation/快照/旧结果部分；
// 逐次确认、窗口 token、Armed/manifest、工具 authorize/result mapping 留后续切片。

#include <boost/ut.hpp>

#include "CLFCore/CLFComputerUseManager.hpp"
#include "CLFCore/CLFComputerUseClientBackend.hpp"
#include "CLFCore/CLFComputerUsePrompt.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFNetwork/CLFHttpClient.hpp"
#include "CLFCore/CLFToolExecutor.hpp"
#include "CLFTools/CLFComputerUseTools.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#endif

#include <atomic>
#include <array>
#include <chrono>
#include <deque>
#include <fstream>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace boost::ut;
using namespace CLF::CLFCore;
using CLF::CLFCua::CLFCuaSteadyClock;

namespace {
struct FakeBackend final : ICLFCuaBackend {
    mutable std::mutex m_mu;
    mutable std::condition_variable m_cv;
    CLFCuaBackendStartResult m_startResult{true, "fake-helper-1.0", false, "", ""};
    CLFCuaBackendShutdownResult m_shutdownResult{true, "", ""};
    bool m_blockStart = false;
    bool m_blockShutdown = false;
    bool m_startEntered = false;
    bool m_shutdownEntered = false;
    bool m_releaseStart = false;
    bool m_releaseShutdown = false;
    int m_startCalls = 0;
    int m_shutdownCalls = 0;
    int m_cancelCalls = 0;
    std::deque<CLF::CLFCua::CLFCuaCallResult> m_callResults;
    int m_callCalls = 0;
    bool m_blockCall = false;
    bool m_callEntered = false;
    bool m_releaseCall = false;
    CLF::CLFCua::CLFCuaMethod m_lastMethod = CLF::CLFCua::CLFCuaMethod::Hello;
    nlohmann::json m_lastParams = nlohmann::json::object();

    CLFCuaBackendStartResult start() override {
        std::unique_lock<std::mutex> lk(m_mu);
        ++m_startCalls;
        m_startEntered = true;
        m_cv.notify_all();
        if (m_blockStart) m_cv.wait(lk, [&] { return m_releaseStart; });
        return m_startResult;
    }
    CLFCuaBackendShutdownResult shutdown() override {
        std::unique_lock<std::mutex> lk(m_mu);
        ++m_shutdownCalls;
        m_shutdownEntered = true;
        m_cv.notify_all();
        if (m_blockShutdown) m_cv.wait(lk, [&] { return m_releaseShutdown; });
        return m_shutdownResult;
    }
    CLF::CLFCua::CLFCuaCallResult call(CLF::CLFCua::CLFCuaMethod method,
                                       const nlohmann::json& params) override {
        std::unique_lock<std::mutex> lk(m_mu);
        ++m_callCalls;
        m_lastMethod = method;
        m_lastParams = params;
        m_callEntered = true;
        m_cv.notify_all();
        if (m_blockCall) m_cv.wait(lk, [&] { return m_releaseCall; });
        if (m_callResults.empty()) {
            CLF::CLFCua::CLFCuaCallResult none;
            none.m_code = "CUA_NOT_READY";
            none.m_message = "fake backend has no scripted call result";
            return none;
        }
        auto result = m_callResults.front();
        m_callResults.pop_front();
        return result;
    }
    void enqueueCall(CLF::CLFCua::CLFCuaCallResult result) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_callResults.push_back(std::move(result));
    }
    bool cancelActive() override {
        std::lock_guard<std::mutex> lk(m_mu);
        ++m_cancelCalls;
        m_cv.notify_all();
        return true;
    }
    int cancelCalls() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_cancelCalls;
    }
    void blockCall(bool block) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_blockCall = block;
        if (block) m_releaseCall = false;
    }
    void releaseCall() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_releaseCall = true;
        m_cv.notify_all();
    }
    bool waitCallEntered(unsigned ms = 3000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return m_callEntered; });
    }
    void resetCallState() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_callEntered = false;
        m_blockCall = false;
        m_releaseCall = false;
    }
    void setStartResult(CLFCuaBackendStartResult result) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_startResult = std::move(result);
    }
    void setShutdownResult(CLFCuaBackendShutdownResult result) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_shutdownResult = std::move(result);
    }
    void blockStart(bool block) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_blockStart = block;
        if (block) m_releaseStart = false;
    }
    void blockShutdown(bool block) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_blockShutdown = block;
        if (block) m_releaseShutdown = false;
    }
    void releaseStart() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_releaseStart = true;
        m_cv.notify_all();
    }
    void releaseShutdown() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_releaseShutdown = true;
        m_cv.notify_all();
    }
    bool waitStartEntered(unsigned ms = 3000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return m_startEntered; });
    }
    bool waitShutdownEntered(unsigned ms = 3000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return m_shutdownEntered; });
    }
    int startCalls() const { std::lock_guard<std::mutex> lk(m_mu); return m_startCalls; }
    int shutdownCalls() const { std::lock_guard<std::mutex> lk(m_mu); return m_shutdownCalls; }
    int callCalls() const { std::lock_guard<std::mutex> lk(m_mu); return m_callCalls; }
    CLF::CLFCua::CLFCuaMethod lastMethod() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_lastMethod;
    }
    nlohmann::json lastParams() const { std::lock_guard<std::mutex> lk(m_mu); return m_lastParams; }
};

CLF::CLFCua::CLFCuaCallResult scriptedOk(nlohmann::json result) {
    CLF::CLFCua::CLFCuaCallResult r;
    r.m_ok = true;
    r.m_fromHelper = true;
    r.m_frame.m_isResponse = true;
    r.m_frame.m_ok = true;
    r.m_frame.m_result = std::move(result);
    return r;
}

CLF::CLFCua::CLFCuaCallResult scriptedError(std::string code, std::string message = {},
                                            bool faulted = false, bool fromHelper = true) {
    CLF::CLFCua::CLFCuaCallResult r;
    r.m_ok = false;
    r.m_fromHelper = fromHelper;
    r.m_code = std::move(code);
    r.m_message = std::move(message);
    r.m_faulted = faulted;
    return r;
}

nlohmann::json oneWindowListResult(const std::string& rawId = "0x1001",
                                   const std::string& title = "Alpha",
                                   const std::string& app = "alpha.exe",
                                   std::uint64_t pid = 111, bool locked = false) {
    return nlohmann::json{
        {"environment", {{"platform", "windows"},
                         {"input_routes", nlohmann::json::array({"window_messages"})},
                         {"session_locked", locked}}},
        {"windows", nlohmann::json::array({
            {{"window_id", rawId}, {"pid", pid}, {"title", title}, {"app", app},
             {"client_width", 800}, {"client_height", 600}, {"minimized", false}}
        })}};
}

nlohmann::json screenshotResult(const std::string& path, int width = 800, int height = 600,
                                bool scaled = false) {
    return nlohmann::json{{"path", path}, {"mime", "image/png"}, {"size", 1234},
                          {"source_width", scaled ? 1600 : width},
                          {"source_height", scaled ? 1200 : height},
                          {"width", width}, {"height", height},
                          {"client_width", 800}, {"client_height", 600},
                          {"dpi", 144}, {"scaled", scaled}};
}

CLFImageDeliveryManifest cuaManifest(std::uint64_t generation, std::uint64_t captureSeq,
                                     const std::string& path, std::uintmax_t sizeBytes = 1234) {
    CLFImageDeliveryManifest manifest;
    CLFImageDeliveryManifestItem item;
    item.m_ref.m_path = path;
    item.m_ref.m_mimeType = "image/png";
    item.m_ref.m_sizeBytes = sizeBytes;
    item.m_ref.m_source = "tool:computer_screenshot";
    item.m_ref.m_cuaCaptureTag = CLFCuaCaptureTag{generation, captureSeq};
    item.m_toolCallId = "call-1";
    item.m_captureTag = CLFCuaCaptureTag{generation, captureSeq};
    manifest.m_items.push_back(std::move(item));
    return manifest;
}

template <typename Pred>
bool eventually(Pred pred, unsigned guardMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(guardMs);
    for (;;) {
        if (pred()) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

struct ManagerFixture {
    std::shared_ptr<FakeBackend> backend = std::make_shared<FakeBackend>();
    std::shared_ptr<CLFCuaSteadyClock> clock = std::make_shared<CLFCuaSteadyClock>();
    std::unique_ptr<CLFComputerUseManager> manager;

    ManagerFixture() { reset(); }
    void reset() {
        manager = std::make_unique<CLFComputerUseManager>(backend, clock);
        manager->setMasterEnabled(true);
        manager->setModelVisionCapable(true);
        manager->setVisionEnabled(true);
        manager->setHelperPresent(true);
    }
    CLFComputerUseManager* operator->() { return manager.get(); }
    CLFComputerUseManager& operator*() { return *manager; }
};

struct ArmedFixture {
    std::string token;
    std::uint64_t generation = 0;
    std::uint64_t responseId = 0;
    CLFComputerUseObservation observation;
};

ArmedFixture armWindow(ManagerFixture& m, std::uint64_t responseId = 7,
                       const std::string& path = "C:/private/armed.png",
                       int shotWidth = 800, int shotHeight = 600, bool scaled = false) {
    expect(m->on().m_ok);
    expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
    m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
    const auto listed = m->listWindows();
    expect(listed.m_ok && listed.m_json["windows"].size() == 1u);
    ArmedFixture armed;
    armed.token = listed.m_json["windows"][0]["window_id"].get<std::string>();
    armed.responseId = responseId;
    m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
    m.backend->enqueueCall(scriptedOk(screenshotResult(path, shotWidth, shotHeight, scaled)));
    const auto shot = m->screenshot(armed.token);
    expect(shot.m_ok);
    armed.observation = m->observation();
    armed.generation = m->snapshot().m_generation;
    expect(armed.observation.m_state == CLFComputerUseObservationState::Captured);
    m->onImagesDelivered(cuaManifest(armed.generation, armed.observation.m_captureSeq,
                                      armed.observation.m_pngPath), responseId);
    expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
    return armed;
}

class ScriptedCuaHttp final : public CLF::CLFNetwork::ICLFHttpClient {
public:
    std::deque<CLF::CLFNetwork::CLFHttpResponse> responses;
    std::vector<std::string> bodies;
    void setTimeout(int) override {}
    void abort() override {}
    void push(std::string body) {
        CLF::CLFNetwork::CLFHttpResponse response;
        response.m_statusCode = 200;
        response.m_body = std::move(body);
        responses.push_back(std::move(response));
    }
    CLF::CLFNetwork::CLFHttpResponse postJson(const std::string&, const std::string& body) override {
        bodies.push_back(body);
        if (responses.empty()) throw std::runtime_error("ScriptedCuaHttp exhausted");
        auto response = std::move(responses.front());
        responses.pop_front();
        return response;
    }
    CLF::CLFNetwork::CLFHttpResponse postJsonStream(
        const std::string&, const std::string&, std::function<void(const std::string&)>) override {
        throw std::runtime_error("ScriptedCuaHttp: stream not expected");
    }
};

std::string cuaToolCallBody(const std::string& name, const std::string& id,
                            const nlohmann::json& arguments) {
    nlohmann::json function{{"name", name}, {"arguments", arguments.dump()}};
    nlohmann::json call{{"id", id}, {"type", "function"}, {"function", std::move(function)}};
    nlohmann::json message{{"role", "assistant"}, {"content", nullptr},
                           {"tool_calls", nlohmann::json::array({std::move(call)})}};
    nlohmann::json choice{{"message", std::move(message)}, {"finish_reason", "tool_calls"}};
    return nlohmann::json{{"choices", nlohmann::json::array({std::move(choice)})}}.dump();
}

std::string cuaStopBody(const std::string& content) {
    nlohmann::json choice{{"message", {{"role", "assistant"}, {"content", content}}},
                          {"finish_reason", "stop"}};
    return nlohmann::json{{"choices", nlohmann::json::array({std::move(choice)})}}.dump();
}

#ifdef _WIN32
std::mutex g_realMu;
std::wstring g_realText;
int g_realMouseDowns = 0;
int g_realKeyDowns = 0;
int g_realWheels = 0;
int g_realLastWheelDelta = 0;

LRESULT CALLBACK managerRealWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) {
        std::lock_guard<std::mutex> lk(g_realMu);
        g_realText.push_back(static_cast<wchar_t>(wp));
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) {
        std::lock_guard<std::mutex> lk(g_realMu);
        ++g_realMouseDowns;
        return 0;
    }
    if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP) return 0;
    if (msg == WM_KEYDOWN) {
        std::lock_guard<std::mutex> lk(g_realMu);
        ++g_realKeyDowns;
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        std::lock_guard<std::mutex> lk(g_realMu);
        ++g_realWheels;
        g_realLastWheelDelta = static_cast<short>(HIWORD(wp));
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct RealManagerWindow {
    HINSTANCE m_instance = GetModuleHandleW(nullptr);
    std::wstring m_class;
    std::wstring m_title;
    std::thread m_thread;
    HWND m_hwnd = nullptr;
    std::atomic<DWORD> m_threadId{0};

    RealManagerWindow() {
        const std::wstring suffix = std::to_wstring(GetCurrentProcessId());
        m_class = L"CLFManagerRealWindow_" + suffix;
        m_title = L"CLFManagerRealTarget_" + suffix;
        WNDCLASSW wc{};
        wc.lpfnWndProc = managerRealWndProc;
        wc.hInstance = m_instance;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = m_class.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready;
        m_thread = std::thread([this, &ready] {
            m_threadId = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, m_class.c_str(), m_title.c_str(), WS_OVERLAPPEDWINDOW,
                                     60, 60, 420, 260, nullptr, nullptr, m_instance, nullptr);
            if (h) {
                ShowWindow(h, SW_SHOWNOACTIVATE);
                UpdateWindow(h);
            }
            ready.set_value(h);
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        });
        m_hwnd = ready.get_future().get();
    }
    ~RealManagerWindow() {
        if (m_thread.joinable()) {
            const DWORD tid = m_threadId.load();
            if (tid != 0) PostThreadMessageW(tid, WM_QUIT, 0, 0);
            m_thread.join();
        }
        UnregisterClassW(m_class.c_str(), m_instance);
    }
    RealManagerWindow(const RealManagerWindow&) = delete;
    RealManagerWindow& operator=(const RealManagerWindow&) = delete;
};
#endif
} // namespace

suite qa_CLFComputerUseManager = [] {
    "MG-01：默认 master=false→on 得 CUA_DISABLED 留 Disabled 不 spawn；新会话不继承状态"_test = [] {
        auto backend = std::make_shared<FakeBackend>();
        CLFComputerUseManager manager(backend);
        expect(manager.state() == CLFComputerUseState::Disabled);
        const auto initial = manager.snapshot();
        expect(initial.m_state == CLFComputerUseState::Disabled);
        expect(initial.m_generation == 0u && initial.m_revision == 0u);
        expect(initial.m_observationState == CLFComputerUseObservationState::Closed);
        expect(initial.m_deniedCount == 0u);
        manager.setModelVisionCapable(true);
        manager.setVisionEnabled(true);
        manager.setHelperPresent(true);
        const auto r = manager.on();
        expect(!r.m_ok && r.m_errorCode == "CUA_DISABLED");
        expect(manager.state() == CLFComputerUseState::Disabled);
        expect(manager.snapshot().m_reasonCode == "CUA_DISABLED");
        expect(backend->startCalls() == 0);
        expect(manager.snapshot().m_generation == 0u);
        // 新 Manager 从 Disabled 开始，不继承任何旧会话状态。
        ManagerFixture old;
        expect(old->on().m_ok);
        expect(old.backend->waitStartEntered());
        old.backend->releaseStart();
        expect(eventually([&] { return old->state() == CLFComputerUseState::Ready; }));
        ManagerFixture fresh;
        expect(fresh->state() == CLFComputerUseState::Disabled);
        expect(fresh->snapshot().m_generation == 0u);
        expect(fresh->snapshot().m_reasonCode.empty());
    };

    "MG-02：master/模型/vision/helper 四项前置分别拒绝且不 spawn；全部满足仍未 on 时保持 Disabled"_test = [] {
        ManagerFixture m;
        m->setModelVisionCapable(false);
        auto r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_MODEL_UNSUPPORTED");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);
        expect(m->snapshot().m_reasonCode == "CUA_MODEL_UNSUPPORTED");

        m->setModelVisionCapable(true);
        m->setVisionEnabled(false);
        r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_VISION_OFF");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);

        m->setVisionEnabled(true);
        m->setHelperPresent(false);
        r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_UNSUPPORTED");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);

        m->setHelperPresent(true);
        m->setMasterEnabled(false);
        r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_DISABLED");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);
        expect(m->snapshot().m_revision > 0u);
    };

    "MG-03/14：on 同步 Starting 非阻塞→后台 Ready；重复 on 拒；off 非阻塞 Stopping→Disabled 可再 on gen++"_test = [] {
        ManagerFixture m;
        m.backend->blockStart(true);
        const auto start = m->on();
        expect(start.m_ok);
        expect(m->state() == CLFComputerUseState::Starting);
        expect(m->snapshot().m_state == CLFComputerUseState::Starting);
        expect(m->snapshot().m_generation == 1u);
        expect(m.backend->waitStartEntered());
        const auto again = m->on();
        expect(!again.m_ok && again.m_errorCode == "CUA_NOT_READY");
        expect(m.backend->startCalls() == 1);
        expect(m->state() == CLFComputerUseState::Starting);
        m.backend->releaseStart();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m->helperVersion() == "fake-helper-1.0");
        expect(!m->sessionLocked());
        expect(m->snapshot().m_generation == 1u);
        expect(m.backend->startCalls() == 1);

        m.backend->blockShutdown(true);
        const auto off = m->requestOff();
        expect(off.m_ok);
        expect(m->state() == CLFComputerUseState::Stopping);
        expect(m->snapshot().m_generation == 2u);
        expect(m.backend->waitShutdownEntered());
        const auto duringStop = m->on();
        expect(!duringStop.m_ok && duringStop.m_errorCode == "CUA_NOT_READY");
        expect(m.backend->startCalls() == 1);
        expect(m->requestOff().m_ok); // Stopping 重复 off 幂等、不再增 gen/调用
        expect(m->snapshot().m_generation == 2u);
        expect(m.backend->shutdownCalls() == 1);
        m.backend->blockShutdown(false);
        m.backend->releaseShutdown();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        expect(m->helperVersion().empty());

        m.backend->releaseStart();
        m.backend->blockStart(false);
        expect(m->on().m_ok);
        expect(m->snapshot().m_generation == 3u);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m.backend->startCalls() == 2);
    };

    "MG-03/17：hello 失败→Faulted 不自动重启；Faulted 直接 on 拒；Faulted→off→Stopping→Disabled 后可重新 on"_test = [] {
        ManagerFixture m;
        m.backend->setStartResult(CLFCuaBackendStartResult{false, "", false, "CUA_TIMEOUT", "hello timeout"});
        m.backend->blockStart(true);
        expect(m->on().m_ok);
        expect(m->state() == CLFComputerUseState::Starting);
        expect(m.backend->waitStartEntered());
        m.backend->releaseStart();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Faulted; }));
        expect(m->snapshot().m_reasonCode == "CUA_TIMEOUT");
        expect(m.backend->startCalls() == 1);
        const auto directOn = m->on();
        expect(!directOn.m_ok && directOn.m_errorCode == "CUA_NOT_READY");
        expect(m->state() == CLFComputerUseState::Faulted);
        expect(m.backend->startCalls() == 1);

        m.backend->blockStart(false);
        m.backend->releaseStart();
        const auto genBefore = m->snapshot().m_generation;
        const auto off = m->requestOff();
        expect(off.m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        expect(m->snapshot().m_generation == genBefore + 1u);
        expect(m.backend->shutdownCalls() == 1);

        m.backend->setStartResult(CLFCuaBackendStartResult{true, "fake-helper-2", true, "", ""});
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m->helperVersion() == "fake-helper-2");
        expect(m->sessionLocked());
        expect(m.backend->startCalls() == 2);
    };

    "MG-17：Starting 时立即 off→Stopping→Disabled；旧 generation hello 晚成功被忽略、不武装不复 Ready"_test = [] {
        ManagerFixture m;
        m.backend->blockStart(true);
        expect(m->on().m_ok);
        expect(m.backend->waitStartEntered());
        expect(m->snapshot().m_generation == 1u);
        const auto off = m->requestOff(); // shutdown 默认立即成功
        expect(off.m_ok);
        expect(m->snapshot().m_generation == 2u);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        const auto revAtDisabled = m->snapshot().m_revision;
        m.backend->releaseStart(); // 迟到的 gen1 hello success
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        expect(m->state() == CLFComputerUseState::Disabled);
        expect(m->helperVersion().empty());
        expect(m->snapshot().m_generation == 2u);
        expect(m->snapshot().m_revision == revAtDisabled);
    };

    "MG-15：状态发布快照 revision 单调、状态序列正确；回调在状态锁外可重入查询，旧 revision 不覆盖新"_test = [] {
        ManagerFixture m;
        std::mutex listMu;
        std::vector<CLFComputerUseUiSnapshot> seen;
        std::atomic<int> callbackEntered{0};
        m->setUiListener([&](const CLFComputerUseUiSnapshot& snapshot) {
            ++callbackEntered;
            // 若回调持 Manager 状态锁，这里查询会死锁。
            (void)m->state();
            (void)m->snapshot();
            expect(snapshot.m_generation <= 3u);
            expect(snapshot.m_revision > 0u);
            std::lock_guard<std::mutex> lk(listMu);
            seen.push_back(snapshot);
        });
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m->requestOff().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        std::vector<CLFComputerUseUiSnapshot> snapshots;
        {
            std::lock_guard<std::mutex> lk(listMu);
            snapshots = seen;
        }
        expect(callbackEntered.load() >= 4);
        std::uint64_t lastRevision = 0;
        std::vector<CLFComputerUseState> states;
        for (const auto& s : snapshots) {
            expect(s.m_revision > lastRevision);
            lastRevision = s.m_revision;
            if (states.empty() || states.back() != s.m_state) states.push_back(s.m_state);
        }
        expect(states.size() == 4u);
        if (states.size() == 4u) {
            expect(states[0] == CLFComputerUseState::Starting);
            expect(states[1] == CLFComputerUseState::Ready);
            expect(states[2] == CLFComputerUseState::Stopping);
            expect(states[3] == CLFComputerUseState::Disabled);
        }
        expect(m->snapshot().m_revision == lastRevision);
    };

    "MG-03：shutdown 失败→Stopping 后 Faulted；再次 off 重试成功→Disabled"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->setShutdownResult(CLFCuaBackendShutdownResult{false, "CUA_TIMEOUT", "shutdown ack timeout"});
        expect(m->requestOff().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Faulted; }));
        expect(m->snapshot().m_reasonCode == "CUA_TIMEOUT");
        expect(m.backend->shutdownCalls() == 1);
        m.backend->setShutdownResult(CLFCuaBackendShutdownResult{true, "", ""});
        expect(m->requestOff().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        expect(m.backend->shutdownCalls() == 2);
        expect(m->on().m_ok);
    };

    "MG-01/02/03：list_windows 仅 Ready 可调用；Disabled→CUA_DISABLED、Starting/Stopping→CUA_NOT_READY 零 backend"_test = [] {
        ManagerFixture m;
        auto r = m->listWindows();
        expect(!r.m_ok && r.m_errorCode == "CUA_DISABLED");
        expect(m.backend->callCalls() == 0);
        m.backend->blockStart(true);
        expect(m->on().m_ok);
        expect(m->state() == CLFComputerUseState::Starting);
        r = m->listWindows();
        expect(!r.m_ok && r.m_errorCode == "CUA_NOT_READY");
        expect(m.backend->callCalls() == 0);
        expect(m.backend->waitStartEntered());
        m.backend->releaseStart();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->blockShutdown(true);
        expect(m->requestOff().m_ok);
        expect(m->state() == CLFComputerUseState::Stopping);
        r = m->listWindows();
        expect(!r.m_ok && r.m_errorCode == "CUA_NOT_READY");
        expect(m.backend->callCalls() == 0);
        m.backend->blockShutdown(false);
        m.backend->releaseShutdown();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
    };

    "MG-06：list_windows 随机 opaque token/净化元数据；每次新列表新 nonce，旧 token 不再出现，裸 HWND 不泄漏"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        const nlohmann::json helperResult{
            {"environment", {{"platform", "windows"},
                             {"input_routes", nlohmann::json::array({"window_messages"})},
                             {"session_locked", true}}},
            {"windows", nlohmann::json::array({
                {{"window_id", "0x1001"}, {"pid", 111}, {"title", "Alpha"}, {"app", "alpha.exe"},
                 {"client_width", 800}, {"client_height", 600}, {"minimized", false}},
                {{"window_id", "0x2002"}, {"pid", 222}, {"title", "Beta"}, {"app", "beta.exe"},
                 {"client_width", 500}, {"client_height", 400}, {"minimized", true}}
            })}};
        m.backend->enqueueCall(scriptedOk(helperResult));
        const auto first = m->listWindows();
        expect(first.m_ok);
        expect(m.backend->callCalls() == 1);
        expect(m.backend->lastMethod() == CLF::CLFCua::CLFCuaMethod::ListWindows);
        expect(m.backend->lastParams().empty());
        expect(first.m_json.value("cua", false) == true);
        expect(first.m_json.value("status", "") == "ok");
        expect(first.m_json["environment"].value("platform", "") == "windows");
        expect(first.m_json["environment"]["input_routes"] == nlohmann::json::array({"window_messages"}));
        expect(first.m_json["environment"]["session_locked"] == true);
        expect(m->sessionLocked());
        expect(first.m_json["windows"].size() == 2u);
        const std::string tokenA = first.m_json["windows"][0]["window_id"].get<std::string>();
        const std::string tokenB = first.m_json["windows"][1]["window_id"].get<std::string>();
        expect(tokenA != tokenB);
        expect(tokenA != "0x1001" && tokenB != "0x2002");
        expect(tokenA.find("0x") == std::string::npos && tokenA.find("1001") == std::string::npos);
        expect(tokenB.find("2002") == std::string::npos);
        const std::string dump = first.m_json.dump();
        expect(dump.find("0x1001") == std::string::npos && dump.find("0x2002") == std::string::npos);
        expect(first.m_json["windows"][0]["title"] == "Alpha");
        expect(first.m_json["windows"][0]["app"] == "alpha.exe");
        expect(first.m_json["windows"][0]["pid"] == 111);
        expect(first.m_json["windows"][0]["client_width"] == 800);
        expect(first.m_json["windows"][0]["client_height"] == 600);
        expect(first.m_json["windows"][0]["minimized"] == false);
        expect(first.m_json["windows"][1]["minimized"] == true);

        // 第二次 list：新 nonce → 新 token；旧 token 不在新结果中（旧列表身份已被替换）。
        m.backend->enqueueCall(scriptedOk(nlohmann::json{
            {"environment", {{"platform", "windows"},
                             {"input_routes", nlohmann::json::array({"window_messages"})},
                             {"session_locked", false}}},
            {"windows", nlohmann::json::array({
                {{"window_id", "0x1001"}, {"pid", 111}, {"title", "Alpha"}, {"app", "alpha.exe"},
                 {"client_width", 800}, {"client_height", 600}, {"minimized", false}}
            })}}));
        const auto second = m->listWindows();
        expect(second.m_ok && second.m_json["windows"].size() == 1u);
        const std::string tokenA2 = second.m_json["windows"][0]["window_id"].get<std::string>();
        expect(tokenA2 != tokenA && tokenA2 != tokenB && tokenA2 != "0x1001");
        expect(second.m_json["environment"]["session_locked"] == false);
        expect(!m->sessionLocked());
        expect(m.backend->callCalls() == 2);
        expect(m->state() == CLFComputerUseState::Ready);
    };

    "MG-06/17：list_windows 在途时 off→旧 generation 结果丢弃；backend fault→Manager Faulted"_test = [] {
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedOk(nlohmann::json{
                {"environment", {{"platform", "windows"},
                                 {"input_routes", nlohmann::json::array({"window_messages"})},
                                 {"session_locked", false}}},
                {"windows", nlohmann::json::array()}}));
            m.backend->blockCall(true);
            auto future = std::async(std::launch::async, [&] { return m->listWindows(); });
            expect(m.backend->waitCallEntered());
            expect(m->requestOff().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
            m.backend->blockCall(false);
            m.backend->releaseCall();
            const auto result = future.get();
            expect(!result.m_ok && result.m_errorCode == "CUA_NOT_READY");
            expect(m->state() == CLFComputerUseState::Disabled);
        }
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedError("CUA_HELPER_CRASHED", "helper EOF", true, false));
            const auto result = m->listWindows();
            expect(!result.m_ok && result.m_errorCode == "CUA_HELPER_CRASHED");
            expect(m->state() == CLFComputerUseState::Faulted);
            expect(m->snapshot().m_reasonCode == "CUA_HELPER_CRASHED");
            expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
        }
    };

    "MG-06：list_windows 拒绝 protocol 异常（>100/缺 windows/环境谎报）且不崩溃不发布 token"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        for (const nlohmann::json& bad : {
                 nlohmann::json{{"environment", {{"platform", "linux"}}}, {"windows", nlohmann::json::array()}},
                 nlohmann::json{{"windows", "not-array"}},
                 nlohmann::json::object()}) {
            m.backend->enqueueCall(scriptedOk(bad));
            const auto r = m->listWindows();
            expect(!r.m_ok && r.m_errorCode == "CUA_PROTOCOL_ERROR");
            expect(m->state() == CLFComputerUseState::Ready);
        }
    };

    "MG-04/07：截图确认允许→先Close旧观察→backend采集→Captured；再截图替换seq；失败也Close旧观察"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const auto listed = m->listWindows();
        expect(listed.m_ok && listed.m_json["windows"].size() == 1u);
        const std::string token = listed.m_json["windows"][0]["window_id"].get<std::string>();
        std::vector<CLFComputerUseConfirmRequest> requests;
        std::vector<CLFComputerUseObservationState> obsDuringConfirm;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
            requests.push_back(request);
            obsDuringConfirm.push_back(m->observation().m_state);
            expect(m->state() == CLFComputerUseState::Ready); // 确认等待不持状态锁
            return CLFCuaConfirmDecision::Allow;
        });
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/shot1.png", 800, 600, true)));
        const auto first = m->screenshot(token);
        expect(first.m_ok);
        expect(first.m_json.value("cua", false) == true);
        expect(first.m_json.value("status", "") == "captured");
        expect(first.m_json.value("window_id", "") == token);
        const std::string capture1 = first.m_json.value("capture_id", "");
        expect(capture1.rfind("c:", 0) == 0);
        expect(first.m_json["image"].value("media_type", "") == "image/png");
        expect(first.m_json["image"].value("width", 0) == 800 && first.m_json["image"].value("height", 0) == 600);
        expect(first.m_json["image"].value("client_width", 0) == 800);
        expect(first.m_json["image"].value("client_height", 0) == 600);
        expect(first.m_json["image"].value("dpi", 0) == 144);
        expect(first.m_json["image"].value("scaled", false) == true);
        expect(requests.size() == 1u);
        if (!requests.empty()) {
            expect(requests[0].m_windowToken == token);
            expect(requests[0].m_title == "Alpha" && requests[0].m_app == "alpha.exe");
            expect(requests[0].m_pid == 111u && requests[0].m_action == "screenshot");
        }
        expect(obsDuringConfirm.size() == 1u && obsDuringConfirm[0] == CLFComputerUseObservationState::Closed);
        expect(m.backend->callCalls() == 2);
        expect(m.backend->lastMethod() == CLF::CLFCua::CLFCuaMethod::Screenshot);
        const auto params = m.backend->lastParams();
        expect(params.value("window_id", "") == "0x1001");
        const std::string fileName = params.value("file_name", "");
        expect(fileName.rfind("cua-", 0) == 0 && fileName.size() > 8u);
        expect(fileName.find("..") == std::string::npos && fileName.find('/') == std::string::npos &&
               fileName.find('\\') == std::string::npos && fileName.find(':') == std::string::npos);
        auto obs = m->observation();
        expect(obs.m_state == CLFComputerUseObservationState::Captured);
        expect(obs.m_captureSeq == 1u && obs.m_captureId == capture1);
        expect(obs.m_windowToken == token && obs.m_pngPath == "C:/private/shot1.png");
        expect(obs.m_pngSizeBytes == 1234u && obs.m_shotWidth == 800 && obs.m_shotHeight == 600);
        expect(obs.m_clientWidth == 800 && obs.m_clientHeight == 600 && obs.m_dpi == 144 && obs.m_scaled);
        expect(obs.m_boundResponseId == 0u);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Captured);

        // 第二次允许的截图：先关闭旧 Captured，再采集；新 captureSeq/captureId/path。
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/shot2.png", 640, 480, false)));
        const auto second = m->screenshot(token);
        expect(second.m_ok && second.m_json.value("status", "") == "captured");
        expect(requests.size() == 2u);
        expect(obsDuringConfirm.size() == 2u && obsDuringConfirm[1] == CLFComputerUseObservationState::Captured);
        const std::string capture2 = second.m_json.value("capture_id", "");
        expect(capture2 != capture1);
        const auto obs2 = m->observation();
        expect(obs2.m_state == CLFComputerUseObservationState::Captured);
        expect(obs2.m_captureSeq == 2u && obs2.m_captureId == capture2);
        expect(obs2.m_pngPath == "C:/private/shot2.png" && obs2.m_shotWidth == 640 && obs2.m_shotHeight == 480);
        expect(!obs2.m_scaled && obs2.m_dpi == 144);

        // 新截图确认允许但采集失败：旧观察已 Close，不能复活旧图；seq 不复用/不回退。
        m.backend->enqueueCall(scriptedError("CUA_CAPTURE_FAILED", "capture failed"));
        const auto failed = m->screenshot(token);
        expect(!failed.m_ok && failed.m_errorCode == "CUA_CAPTURE_FAILED");
        expect(failed.m_json.value("status", "") == "error");
        expect(requests.size() == 3u && obsDuringConfirm[2] == CLFComputerUseObservationState::Captured);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
        expect(m->state() == CLFComputerUseState::Ready);
        // 之后成功的新捕获 seq 单调继续，不回到1/2。
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/shot3.png")));
        const auto third = m->screenshot(token);
        expect(third.m_ok && m->observation().m_captureSeq == 3u);
    };

    "MG-04：截图拒绝/超时→denied 该 token 后续 ACCESS_DENIED 不重弹；另一窗独立；新列表重置 denied"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        nlohmann::json two = oneWindowListResult("0x1001", "Alpha", "alpha.exe", 111);
        two["windows"].push_back({{"window_id", "0x2002"}, {"pid", 222}, {"title", "Beta"},
                                  {"app", "beta.exe"}, {"client_width", 500}, {"client_height", 400},
                                  {"minimized", false}});
        m.backend->enqueueCall(scriptedOk(two));
        const auto listed = m->listWindows();
        expect(listed.m_ok && listed.m_json["windows"].size() == 2u);
        const std::string tokenA = listed.m_json["windows"][0]["window_id"].get<std::string>();
        const std::string tokenB = listed.m_json["windows"][1]["window_id"].get<std::string>();
        int confirms = 0;
        std::string lastConfirmToken;
        CLFCuaConfirmDecision decision = CLFCuaConfirmDecision::Deny;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
            ++confirms;
            lastConfirmToken = request.m_windowToken;
            return decision;
        });

        auto denied = m->screenshot(tokenA);
        expect(!denied.m_ok && denied.m_errorCode == "CUA_ACCESS_DENIED");
        expect(confirms == 1 && lastConfirmToken == tokenA);
        expect(m.backend->callCalls() == 1); // only list; no screenshot backend call
        expect(m->snapshot().m_deniedCount == 1u);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        denied = m->screenshot(tokenA);
        expect(!denied.m_ok && denied.m_errorCode == "CUA_ACCESS_DENIED");
        expect(confirms == 1); // 不再弹确认
        expect(m.backend->callCalls() == 1);
        expect(m->snapshot().m_deniedCount == 1u);

        // B 独立：同一列表另一 token 仍可确认并捕获。
        decision = CLFCuaConfirmDecision::Allow;
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/b.png", 500, 400, false)));
        const auto shotB = m->screenshot(tokenB);
        expect(shotB.m_ok && shotB.m_json.value("status", "") == "captured");
        expect(confirms == 2 && lastConfirmToken == tokenB);
        expect(m->snapshot().m_deniedCount == 1u);
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);

        // 新列表清 denied 和旧观察/token。
        m.backend->enqueueCall(scriptedOk(oneWindowListResult("0x3003", "Gamma", "gamma.exe", 333)));
        const auto relisted = m->listWindows();
        expect(relisted.m_ok);
        expect(m->snapshot().m_deniedCount == 0u);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        const std::string tokenC = relisted.m_json["windows"][0]["window_id"].get<std::string>();
        expect(tokenC != tokenA && tokenC != tokenB);
        decision = CLFCuaConfirmDecision::Timeout;
        const auto timedOut = m->screenshot(tokenC);
        expect(!timedOut.m_ok && timedOut.m_errorCode == "CUA_ACCESS_DENIED");
        expect(timedOut.m_message.find("timed out") != std::string::npos);
        expect(confirms == 3 && m->snapshot().m_deniedCount == 1u);
        const auto again = m->screenshot(tokenC);
        expect(!again.m_ok && again.m_errorCode == "CUA_ACCESS_DENIED");
        expect(confirms == 3); // 超时也按拒绝记忆，不再弹
    };

    "MG-12/13：确认期间 off/list轮换/vision关闭→允许后复验拒绝不派发；onImageGateChanged清观察需重拍"_test = [] {
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
            const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
            m.backend->blockShutdown(true);
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                expect(m->requestOff().m_ok);
                return CLFCuaConfirmDecision::Allow;
            });
            const auto r = m->screenshot(token);
            expect(!r.m_ok && r.m_errorCode == "CUA_NOT_READY");
            expect(m.backend->callCalls() == 1); // no screenshot call
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            m.backend->blockShutdown(false);
            m.backend->releaseShutdown();
            expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        }
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
            const std::string oldToken = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
            m.backend->enqueueCall(scriptedOk(oneWindowListResult("0x9999", "New", "new.exe", 999)));
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                // 确认等待期间另线程等价地可调用 listWindows：不持状态锁/不持 callMu。
                const auto inner = m->listWindows();
                expect(inner.m_ok);
                return CLFCuaConfirmDecision::Allow;
            });
            const auto r = m->screenshot(oldToken);
            expect(!r.m_ok && r.m_errorCode == "CUA_WINDOW_INVALID");
            expect(m.backend->callCalls() == 2); // initial list + inner list, no screenshot
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            expect(m->state() == CLFComputerUseState::Ready);
            expect(m->snapshot().m_deniedCount == 0u);
        }
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
            const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                if (confirms == 1) {
                    m->setVisionEnabled(false);
                    m->onImageGateChanged();
                }
                return CLFCuaConfirmDecision::Allow;
            });
            const auto refused = m->screenshot(token);
            expect(!refused.m_ok && refused.m_errorCode == "CUA_VISION_OFF");
            expect(confirms == 1 && m.backend->callCalls() == 1);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            // 恢复视觉≠恢复旧观察：必须重新确认+新采集。
            m->setVisionEnabled(true);
            m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/v.png")));
            const auto restored = m->screenshot(token);
            expect(restored.m_ok && m->observation().m_state == CLFComputerUseObservationState::Captured);
            const auto seqBeforeGate = m->observation().m_captureSeq;
            m->setVisionEnabled(false);
            m->onImageGateChanged();
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
            const int callsBefore = m.backend->callCalls();
            const int confirmsBefore = confirms;
            const auto closed = m->screenshot(token);
            expect(!closed.m_ok && closed.m_errorCode == "CUA_VISION_OFF");
            expect(confirms == confirmsBefore && m.backend->callCalls() == callsBefore);
            m->setVisionEnabled(true);
            m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/v2.png")));
            const auto recaptured = m->screenshot(token);
            expect(recaptured.m_ok);
            expect(m->observation().m_captureSeq == seqBeforeGate + 1u); // 门禁变化不重置 seq
            expect(confirms == confirmsBefore + 1);
        }
    };

    "MG-07/09：仅当前generation+seq+path+source匹配manifest才Armed；零/旧/伪造tag忽略；onResponseFinished只过期绑定Armed"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
        m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/deliver.png")));
        const auto shot = m->screenshot(token);
        expect(shot.m_ok);
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);
        const std::uint64_t generation = m->snapshot().m_generation;
        const auto captured = m->observation();
        expect(generation == 1u && captured.m_captureSeq == 1u);
        const auto manifest = cuaManifest(generation, captured.m_captureSeq, captured.m_pngPath);
        std::uint64_t rev = m->snapshot().m_revision;

        auto zero = manifest;
        zero.m_items[0].m_captureTag = CLFCuaCaptureTag{0, 0};
        zero.m_items[0].m_ref.m_cuaCaptureTag = CLFCuaCaptureTag{0, 0};
        m->onImagesDelivered(zero, 5);
        auto oldGen = manifest;
        oldGen.m_items[0].m_captureTag.m_generation = generation - 1;
        m->onImagesDelivered(oldGen, 5);
        auto oldSeq = manifest;
        oldSeq.m_items[0].m_captureTag.m_captureSeq = captured.m_captureSeq - 1;
        m->onImagesDelivered(oldSeq, 5);
        auto wrongPath = manifest;
        wrongPath.m_items[0].m_ref.m_path = "C:/private/other.png";
        m->onImagesDelivered(wrongPath, 5);
        auto wrongSource = manifest;
        wrongSource.m_items[0].m_ref.m_source = "tool:read_file";
        m->onImagesDelivered(wrongSource, 5);
        auto wrongSize = manifest;
        wrongSize.m_items[0].m_ref.m_sizeBytes = 999;
        m->onImagesDelivered(wrongSize, 5);
        m->onImagesDelivered(manifest, 0); // responseId 0 不武装
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);
        expect(m->observation().m_boundResponseId == 0u);
        expect(m->snapshot().m_revision == rev);

        // 同清单混入普通 read_file 零 tag 项：仅匹配 CUA 项武装。
        auto mixed = manifest;
        CLFImageDeliveryManifestItem other;
        other.m_ref.m_path = "C:/private/read-file.png";
        other.m_ref.m_mimeType = "image/png";
        other.m_ref.m_sizeBytes = 321;
        other.m_ref.m_source = "tool:read_file";
        other.m_toolCallId = "call-other";
        mixed.m_items.insert(mixed.m_items.begin(), std::move(other));
        m->onImagesDelivered(mixed, 7);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        expect(m->observation().m_boundResponseId == 7u);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Armed);
        expect(m->snapshot().m_revision > rev);
        // 已 Armed 后重复/错 responseId 的 manifest 不重新武装/不做第二次回调。
        rev = m->snapshot().m_revision;
        m->onImagesDelivered(manifest, 8);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        expect(m->observation().m_boundResponseId == 7u);
        expect(m->snapshot().m_revision == rev);
        m->onResponseFinished(6);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        expect(m->snapshot().m_revision == rev);
        m->onResponseFinished(7);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
        rev = m->snapshot().m_revision;
        m->onResponseFinished(7); // 幂等
        expect(m->snapshot().m_revision == rev);

        // 新采集 Captured 不被旧 responseId 的 onResponseFinished 关闭；任何回合退出关闭它。
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/new-captured.png")));
        const auto newCapture = m->screenshot(token);
        expect(newCapture.m_ok);
        const auto obsNew = m->observation();
        expect(obsNew.m_state == CLFComputerUseObservationState::Captured && obsNew.m_captureSeq == 2u);
        m->onResponseFinished(7);
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);
        expect(m->observation().m_captureSeq == 2u);
        m->onTurnEnded(CLFImageTurnEndReason::Normal);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
    };

    "MG-09/13：onTurnEnded 六种退出原因均关闭 Captured/Armed；不改变 Ready/generation；onImageGateChanged 清 Armed"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
        m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
        const std::array<CLFImageTurnEndReason, 6> reasons{
            CLFImageTurnEndReason::Normal, CLFImageTurnEndReason::Error,
            CLFImageTurnEndReason::Interrupted, CLFImageTurnEndReason::Exception,
            CLFImageTurnEndReason::Concluded, CLFImageTurnEndReason::WrapUp};
        const std::uint64_t generation = m->snapshot().m_generation;
        std::uint64_t lastSeq = 0;
        for (std::size_t i = 0; i < reasons.size(); ++i) {
            const std::string path = "C:/private/turn-" + std::to_string(i) + ".png";
            m.backend->enqueueCall(scriptedOk(screenshotResult(path)));
            const auto shot = m->screenshot(token);
            expect(shot.m_ok);
            const auto obs = m->observation();
            expect(obs.m_state == CLFComputerUseObservationState::Captured);
            expect(obs.m_captureSeq == lastSeq + 1u);
            lastSeq = obs.m_captureSeq;
            if (i < 3u) {
                m->onImagesDelivered(cuaManifest(generation, obs.m_captureSeq, obs.m_pngPath), 20u + i);
                expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
                expect(m->observation().m_boundResponseId == 20u + i);
            }
            m->onTurnEnded(reasons[i]);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
            expect(m->state() == CLFComputerUseState::Ready);
            expect(m->snapshot().m_generation == generation);
        }
        // onImageGateChanged 同样关闭 Armed 且不清 captureSeq。
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/armed-gate.png")));
        expect(m->screenshot(token).m_ok);
        const auto obs = m->observation();
        m->onImagesDelivered(cuaManifest(generation, obs.m_captureSeq, obs.m_pngPath), 33);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        m->onImageGateChanged();
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
        m->setModelVisionCapable(false);
        m->onImageGateChanged();
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/after-gate.png")));
        const auto after = m->screenshot(token);
        expect(!after.m_ok && after.m_errorCode == "CUA_MODEL_UNSUPPORTED");
        m->setModelVisionCapable(true);
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/after-gate2.png")));
        expect(m->screenshot(token).m_ok);
        expect(m->observation().m_captureSeq == obs.m_captureSeq + 1u);
    };

    "MG-05/08：Armed+responseId 后动作确认允许→立即 Close→backend参数映射→dispatched_unverified；第二次动作 stale 零确认"_test = [] {
        ManagerFixture m;
        const ArmedFixture a = armWindow(m, 7);
        int confirms = 0;
        CLFComputerUseConfirmRequest lastRequest;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
            ++confirms;
            lastRequest = request;
            expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
            return CLFCuaConfirmDecision::Allow;
        });
        const int backendCallsBefore = m.backend->callCalls();
        auto wrongResponse = m->input("click", a.token, nlohmann::json{{"x", 10}, {"y", 20}}, 6);
        expect(!wrongResponse.m_ok && wrongResponse.m_errorCode == "CUA_STALE_OBSERVATION");
        expect(confirms == 0 && m.backend->callCalls() == backendCallsBefore);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);

        m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"processed", 2}}));
        const auto result = m->input("click", a.token, nlohmann::json{{"x", 400}, {"y", 300}}, 7);
        expect(result.m_ok);
        expect(result.m_json.value("cua", false) == true);
        expect(result.m_json.value("status", "") == "dispatched_unverified");
        expect(result.m_json.value("dispatched", false) == true);
        expect(result.m_json.value("uncertain", true) == false);
        expect(result.m_json.value("action", "") == "click");
        expect(result.m_json.value("window_id", "") == a.token);
        expect(result.m_json.value("note", "").find("重新截图") != std::string::npos);
        expect(result.m_json.find("error_code") == result.m_json.end());
        expect(confirms == 1);
        expect(lastRequest.m_windowToken == a.token && lastRequest.m_title == "Alpha");
        expect(lastRequest.m_app == "alpha.exe" && lastRequest.m_pid == 111u);
        expect(lastRequest.m_action == "click");
        expect(m.backend->callCalls() == backendCallsBefore + 1);
        expect(m.backend->lastMethod() == CLF::CLFCua::CLFCuaMethod::Click);
        const auto params = m.backend->lastParams();
        expect(params.value("window_id", "") == "0x1001");
        expect(params.value("x", -1) == 400 && params.value("y", -1) == 300);
        expect(params.value("button", "") == "left" && params.value("count", 0) == 1);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
        expect(m->state() == CLFComputerUseState::Ready);

        const auto second = m->input("click", a.token, nlohmann::json{{"x", 10}, {"y", 20}}, 7);
        expect(!second.m_ok && second.m_errorCode == "CUA_STALE_OBSERVATION");
        expect(confirms == 1 && m.backend->callCalls() == backendCallsBefore + 1);
    };

    "MG-05/08：动作确认拒绝/超时→记denied并Close观察、零backend；同token后续动作直接ACCESS_DENIED不重弹"_test = [] {
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 7);
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                return CLFCuaConfirmDecision::Deny;
            });
            const int callsBefore = m.backend->callCalls();
            auto r = m->input("click", a.token, nlohmann::json{{"x", 5}, {"y", 6}}, 7);
            expect(!r.m_ok && r.m_errorCode == "CUA_ACCESS_DENIED");
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
            expect(m->snapshot().m_deniedCount == 1u);
            const auto again = m->input("type_text", a.token, nlohmann::json{{"text", "abc"}}, 7);
            expect(!again.m_ok && again.m_errorCode == "CUA_ACCESS_DENIED");
            const auto other = m->input("press_key", a.token, nlohmann::json{{"key", "Delete"}}, 8);
            expect(!other.m_ok && other.m_errorCode == "CUA_ACCESS_DENIED");
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(m->snapshot().m_deniedCount == 1u);
        }
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 9);
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                return CLFCuaConfirmDecision::Timeout;
            });
            const int callsBefore = m.backend->callCalls();
            const auto r = m->input("scroll", a.token,
                                    nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 0}, {"delta_y", 1}}, 9);
            expect(!r.m_ok && r.m_errorCode == "CUA_ACCESS_DENIED");
            expect(r.m_message.find("timed out") != std::string::npos);
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            expect(m->snapshot().m_deniedCount == 1u);
            const auto again = m->input("press_key", a.token, nlohmann::json{{"key", "Delete"}}, 9);
            expect(!again.m_ok && again.m_errorCode == "CUA_ACCESS_DENIED");
            expect(confirms == 1);
        }
    };

    "MG-11：四类输入严格参数/modifiers/错类型/越界全部前置拒绝：零确认零backend、观察保持Armed"_test = [] {
        ManagerFixture m;
        const ArmedFixture a = armWindow(m, 7);
        int confirms = 0;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
            ++confirms;
            return CLFCuaConfirmDecision::Allow;
        });
        const int callsBefore = m.backend->callCalls();
        const auto rejected = [&](const std::string& action, const nlohmann::json& args,
                                  const std::string& expectedCode) {
            const auto r = m->input(action, a.token, args, 7);
            expect(!r.m_ok && r.m_errorCode == expectedCode);
            expect(confirms == 0);
            expect(m.backend->callCalls() == callsBefore);
            expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        };
        const std::string unsupported = "CUA_INPUT_UNSUPPORTED";
        rejected("click", nlohmann::json{{"x", 1}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"modifiers", nlohmann::json::array()}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"button", "side"}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"button", "right"}, {"count", 2}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"button", "middle"}, {"count", 2}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"count", 3}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"count", 0}}, unsupported);
        rejected("click", nlohmann::json{{"x", "1"}, {"y", 1}}, unsupported);
        rejected("click", nlohmann::json{{"x", 1}, {"y", 1}, {"count", "2"}}, unsupported);
        rejected("click", nlohmann::json{{"x", -1}, {"y", 1}}, "CUA_COORDINATES_OUT_OF_RANGE");
        rejected("click", nlohmann::json{{"x", 800}, {"y", 1}}, "CUA_COORDINATES_OUT_OF_RANGE");
        rejected("click", nlohmann::json{{"x", 1}, {"y", 600}}, "CUA_COORDINATES_OUT_OF_RANGE");
        rejected("scroll", nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 1}}, unsupported);
        rejected("scroll", nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 0}, {"delta_y", 0}}, unsupported);
        rejected("scroll", nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 11}, {"delta_y", 0}}, unsupported);
        rejected("scroll", nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 0}, {"delta_y", -11}}, unsupported);
        rejected("scroll", nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 0}, {"delta_y", 1}, {"modifiers", nlohmann::json::array()}}, unsupported);
        rejected("scroll", nlohmann::json{{"x", 800}, {"y", 1}, {"delta_x", 0}, {"delta_y", 1}}, "CUA_COORDINATES_OUT_OF_RANGE");
        rejected("type_text", nlohmann::json{{"text", ""}}, unsupported);
        rejected("type_text", nlohmann::json{{"text", std::string(2049, 'a')}}, unsupported);
        rejected("type_text", nlohmann::json{{"text", "TOPSECRET\n"}}, unsupported);
        rejected("type_text", nlohmann::json{{"text", "\xF0\x9F\x98\x80"}}, unsupported);
        rejected("type_text", nlohmann::json{{"text", std::string("bad\xFF", 4)}}, unsupported);
        rejected("type_text", nlohmann::json{{"text", "abc"}, {"modifiers", nlohmann::json::array({"Ctrl"})}}, unsupported);
        rejected("type_text", nlohmann::json{{"text", 123}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", "Delete"}, {"modifiers", nlohmann::json::array({"Ctrl"})}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", "Ctrl+A"}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", "F13"}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", "F0"}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", ""}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", "!"}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", 9}}, unsupported);
        rejected("press_key", nlohmann::json{{"key", "Delete"}, {"down_up", true}}, unsupported);
        rejected("drag", nlohmann::json{{"x", 1}, {"y", 1}}, unsupported);
        rejected("click", nlohmann::json::array(), unsupported);
        const auto badText = m->input("type_text", a.token, nlohmann::json{{"text", "TOPSECRET\n"}}, 7);
        expect(badText.m_json.dump().find("TOPSECRET") == std::string::npos);
        expect(m->snapshot().m_deniedCount == 0u);
    };

    "MG-05/11/16：合法边界缩放映射/双轴scroll/2048字符/大小写按键规范化"_test = [] {
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 9, "C:/private/scaled.png", 400, 300, true);
            m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
            m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"processed", 4}}));
            const auto r = m->input("click", a.token,
                                    nlohmann::json{{"x", 200}, {"y", 150}, {"count", 2}}, 9);
            expect(r.m_ok && r.m_json.value("status", "") == "dispatched_unverified");
            const auto p = m.backend->lastParams();
            expect(p.value("x", -1) == 400 && p.value("y", -1) == 300);
            expect(p.value("button", "") == "left" && p.value("count", 0) == 2);
        }
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 11);
            m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
            m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"processed", 1}}));
            const auto r = m->input("scroll", a.token,
                                    nlohmann::json{{"x", 0}, {"y", 0}, {"delta_x", 10}, {"delta_y", -10}}, 11);
            expect(r.m_ok && r.m_json.value("action", "") == "scroll");
            const auto p = m.backend->lastParams();
            expect(p.value("delta_x", 0) == 10 && p.value("delta_y", 0) == -10);
            expect(p.value("x", -1) == 0 && p.value("y", -1) == 0);
        }
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 12);
            int confirms = 0;
            CLFComputerUseConfirmRequest lastRequest;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
                ++confirms;
                lastRequest = request;
                return CLFCuaConfirmDecision::Allow;
            });
            const std::string secret(2048, 'Z');
            m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"sent_utf16_units", 2048}}));
            const auto r = m->input("type_text", a.token, nlohmann::json{{"text", secret}}, 12);
            expect(r.m_ok && r.m_json.value("status", "") == "dispatched_unverified");
            expect(m.backend->lastParams().value("text", "") == secret);
            expect(confirms == 1 && lastRequest.m_action == "type_text");
            expect(r.m_json.dump().find(std::string(16, 'Z')) == std::string::npos);
            expect(lastRequest.m_windowToken == a.token);
        }
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 13);
            m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
            m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"processed", 2}}));
            const auto r = m->input("press_key", a.token, nlohmann::json{{"key", "delete"}}, 13);
            expect(r.m_ok && r.m_json.value("action", "") == "press_key");
            expect(m.backend->lastParams().value("key", "") == "Delete");
            expect(m.backend->lastMethod() == CLF::CLFCua::CLFCuaMethod::PressKey);
        }
    };

    "MG-16：输入结果映射 dispatched_unverified/partial/cancelled/uncertain/error 与三态字段；错误不回显text"_test = [] {
        using CLF::CLFCua::CLFCuaCallResult;
        const auto run = [](const std::string& action, const nlohmann::json& args,
                            const CLFCuaCallResult& reply) {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 7);
            m.backend->enqueueCall(reply);
            const auto r = m->input(action, a.token, args, 7);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            return std::make_pair(r, m->state());
        };
        {
            CLFCuaCallResult reply;
            reply.m_ok = false; reply.m_fromHelper = true; reply.m_code = "CUA_CANCELLED";
            reply.m_dispatched = true; reply.m_uncertain = true; reply.m_sentUtf16Units = 2;
            const auto [r, state] = run("type_text", nlohmann::json{{"text", "ABCD"}}, reply);
            expect(state == CLFComputerUseState::Ready);
            expect(!r.m_ok && r.m_errorCode == "CUA_CANCELLED");
            expect(r.m_json.value("status", "") == "partial");
            expect(r.m_json.value("dispatched", false) == true);
            expect(r.m_json.value("uncertain", false) == true);
            expect(r.m_json.value("sent_utf16_units", 0) == 2);
            expect(r.m_json.dump().find("ABCD") == std::string::npos);
        }
        {
            CLFCuaCallResult reply;
            reply.m_ok = false; reply.m_fromHelper = true; reply.m_code = "CUA_CANCELLED";
            reply.m_dispatched = false; reply.m_uncertain = false;
            const auto [r, state] = run("click", nlohmann::json{{"x", 1}, {"y", 1}}, reply);
            expect(state == CLFComputerUseState::Ready);
            expect(!r.m_ok && r.m_json.value("status", "") == "cancelled");
            expect(r.m_json.value("error_code", "") == "CUA_CANCELLED");
            expect(r.m_json.value("dispatched", true) == false);
            expect(r.m_json.value("uncertain", true) == false);
        }
        {
            CLFCuaCallResult reply;
            reply.m_ok = false; reply.m_fromHelper = true; reply.m_code = "CUA_TIMEOUT";
            reply.m_dispatched = false; reply.m_uncertain = true; reply.m_message = "partial timeout";
            const auto [r, state] = run("scroll", nlohmann::json{{"x", 1}, {"y", 1}, {"delta_x", 0}, {"delta_y", 1}}, reply);
            expect(state == CLFComputerUseState::Ready);
            expect(!r.m_ok && r.m_json.value("status", "") == "uncertain");
            expect(r.m_json.value("error_code", "") == "CUA_TIMEOUT");
            expect(r.m_json.contains("dispatched") && r.m_json["dispatched"].is_boolean() &&
                   r.m_json["dispatched"] == false);
            expect(r.m_json.value("uncertain", false) == true);
        }
        {
            CLFCuaCallResult reply;
            reply.m_ok = false; reply.m_fromHelper = false; reply.m_faulted = true;
            reply.m_code = "CUA_HELPER_CRASHED"; reply.m_message = "helper EOF"; reply.m_uncertain = true;
            const auto [r, state] = run("click", nlohmann::json{{"x", 1}, {"y", 1}}, reply);
            expect(state == CLFComputerUseState::Faulted);
            expect(!r.m_ok && r.m_json.value("status", "") == "uncertain");
            expect(r.m_json.value("error_code", "") == "CUA_HELPER_CRASHED");
            expect(r.m_json.contains("dispatched") && r.m_json["dispatched"].is_null());
            expect(r.m_json.value("uncertain", false) == true);
        }
        {
            CLFCuaCallResult reply;
            reply.m_ok = false; reply.m_fromHelper = false; reply.m_code = "CUA_TIMEOUT";
            reply.m_message = "host deadline"; reply.m_uncertain = true;
            const auto [r, state] = run("click", nlohmann::json{{"x", 1}, {"y", 1}}, reply);
            expect(state == CLFComputerUseState::Ready);
            expect(r.m_json.value("status", "") == "uncertain");
            expect(r.m_json.contains("dispatched") && r.m_json["dispatched"].is_null());
            expect(r.m_json.value("uncertain", false) == true);
        }
        {
            CLFCuaCallResult reply;
            reply.m_ok = false; reply.m_fromHelper = true; reply.m_code = "CUA_INPUT_UNSUPPORTED";
            reply.m_dispatched = false; reply.m_uncertain = false;
            const auto [r, state] = run("click", nlohmann::json{{"x", 1}, {"y", 1}}, reply);
            expect(state == CLFComputerUseState::Ready);
            expect(!r.m_ok && r.m_json.value("status", "") == "error");
            expect(r.m_json.value("error_code", "") == "CUA_INPUT_UNSUPPORTED");
            expect(r.m_json.value("dispatched", true) == false);
            expect(r.m_json.value("uncertain", true) == false);
        }
    };

    "MG-12：动作确认期间 off/vision关闭→允许后复验拒绝、零backend、观察Closed；不保留同意"_test = [] {
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 7);
            int confirms = 0;
            m.backend->blockShutdown(true);
            const int callsBefore = m.backend->callCalls();
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                expect(m->requestOff().m_ok);
                return CLFCuaConfirmDecision::Allow;
            });
            const auto r = m->input("click", a.token, nlohmann::json{{"x", 1}, {"y", 1}}, 7);
            expect(!r.m_ok && (r.m_errorCode == "CUA_NOT_READY" || r.m_errorCode == "CUA_DISABLED"));
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            m.backend->blockShutdown(false);
            m.backend->releaseShutdown();
            expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        }
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 8);
            int confirms = 0;
            const int callsBefore = m.backend->callCalls();
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
                ++confirms;
                expect(request.m_action == "type_text");
                expect(request.m_title == "Alpha" && request.m_app == "alpha.exe");
                m->setVisionEnabled(false);
                m->onImageGateChanged();
                return CLFCuaConfirmDecision::Allow;
            });
            const auto r = m->input("type_text", a.token, nlohmann::json{{"text", "TOPSECRET"}}, 8);
            expect(!r.m_ok && r.m_errorCode == "CUA_VISION_OFF");
            expect(r.m_json.dump().find("TOPSECRET") == std::string::npos);
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            expect(m->state() == CLFComputerUseState::Ready);
        }
    };

    "EX-06/07：ToolExecutor ComputerUse专用gate：未装配/Disabled拒绝CUA_DISABLED；screenshot经可信handler抽取带tag图片；Armed后click经handler执行"_test = [] {
        ManagerFixture m;
        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        CLFAgentLoop agent(config);
        CLF::CLFTools::registerComputerUseTools(agent, &*m, true);
        auto tools = agent.getTools();
        expect(tools.size() == 6u);
        CLFSecurityPolicy policy(CLFSecurityMode::Auto);
        ToolStats stats;
        CLFComputerUseManager* raw = &*m;
        CLFToolExecutor noManager(tools, policy, nullptr, stats, nullptr, nullptr, nullptr, nullptr,
                                  nullptr, nullptr, nullptr, [&] { return true; }, nullptr);
        CLFToolCall listCall{"c1", "computer_list_windows", "{}"};
        CLFToolExecutor::PreparedCall pcNo;
        auto noMgr = noManager.prepare(listCall, pcNo);
        expect(noMgr.kind == CLFToolExecutor::PrepareOutcome::Kind::Fallback);
        expect(noMgr.errorKind == "permission");
        expect(!pcNo.isCuaTool);
        const auto noMgrJson = nlohmann::json::parse(noMgr.fallback.m_content);
        expect(noMgrJson.value("error_code", "") == "CUA_DISABLED");
        std::shared_ptr<CLFComputerUseAttempt> observedAttempt;
        CLFToolExecutor executor(tools, policy, nullptr, stats, nullptr, nullptr, nullptr, nullptr,
                                 nullptr, nullptr, nullptr, [&] { return true; }, raw,
                                 [&](std::shared_ptr<CLFComputerUseAttempt> attempt) {
                                     observedAttempt = std::move(attempt);
                                 });
        CLFToolExecutor::PreparedCall pcDisabled;
        auto disabled = executor.prepare(listCall, pcDisabled);
        expect(disabled.kind == CLFToolExecutor::PrepareOutcome::Kind::Fallback);
        expect(nlohmann::json::parse(disabled.fallback.m_content).value("error_code", "") == "CUA_DISABLED");
        // 普通 ComputerUse 路径绕过旧安全策略（Auto 也绝不由旧 policy 放行）；Manager Ready 才 Ready。
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        CLFToolExecutor::PreparedCall pcList;
        const auto listed = executor.prepare(listCall, pcList);
        expect(listed.kind == CLFToolExecutor::PrepareOutcome::Kind::Ready);
        expect(pcList.isCuaTool);
        expect(pcList.keyParam == "list_windows");
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const auto listRun = executor.run(listCall, pcList);
        expect(nlohmann::json::parse(listRun.result.m_content)["windows"].size() == 1u);
        // 准备一次真实 Manager list/screenshot；Executor handler 必须经 Manager 授权/捕获。
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const auto listResult = m->listWindows();
        expect(listResult.m_ok);
        const std::string token = listResult.m_json["windows"][0]["window_id"].get<std::string>();
        int confirms = 0;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
            ++confirms;
            return CLFCuaConfirmDecision::Allow;
        });
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/executor-captured.png")));
        CLFToolCall shotCall{"c2", "computer_screenshot", nlohmann::json{{"window_id", token}}.dump()};
        CLFToolExecutor::PreparedCall pcShot;
        const int confirmsBeforeShot = confirms;
        const int callsBeforeShot = m.backend->callCalls();
        const auto shotPrepared = executor.prepare(shotCall, pcShot);
        expect(shotPrepared.kind == CLFToolExecutor::PrepareOutcome::Kind::Ready);
        expect(pcShot.isCuaTool && pcShot.keyParam == "screenshot window=" + token);
        expect(confirms == confirmsBeforeShot + 1);
        expect(m.backend->callCalls() == callsBeforeShot);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(pcShot.m_cuaAttempt != nullptr && pcShot.m_cuaAttempt->ready());
        expect(observedAttempt == pcShot.m_cuaAttempt);
        auto shotRun = executor.run(shotCall, pcShot);
        expect(confirms == confirmsBeforeShot + 1);
        expect(m.backend->callCalls() == callsBeforeShot + 1);
        expect(!pcShot.m_cuaAttempt->ready());
        expect(!shotRun.exceptionCaught && shotRun.ok);
        expect(shotRun.resultText == "captured");
        expect(shotRun.result.m_images.size() == 1u);
        if (shotRun.result.m_images.size() == 1u) {
            const auto& ref = shotRun.result.m_images[0];
            const auto obs = m->observation();
            expect(ref.m_source == "tool:computer_screenshot");
            expect(ref.m_path == "C:/private/executor-captured.png" && ref.m_path == obs.m_pngPath);
            expect(ref.m_mimeType == "image/png" && ref.m_sizeBytes == obs.m_pngSizeBytes);
            expect(ref.m_cuaCaptureTag.m_generation == m->snapshot().m_generation);
            expect(ref.m_cuaCaptureTag.m_captureSeq == obs.m_captureSeq);
            expect(obs.m_state == CLFComputerUseObservationState::Captured);
        }
        const auto shotJson = nlohmann::json::parse(shotRun.result.m_content);
        expect(shotJson.value("status", "") == "captured");
        expect(shotRun.result.m_content.find("C:/private/executor-captured.png") == std::string::npos);
        expect(!shotJson.contains("images"));
        // 模型实际收到并交付 manifest→Armed，Executor click handler 以 boundResponseId 调用 Manager.input。
        const auto obs = m->observation();
        m->onImagesDelivered(cuaManifest(m->snapshot().m_generation, obs.m_captureSeq, obs.m_pngPath,
                                          obs.m_pngSizeBytes), 77);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"processed", 2}}));
        CLFToolCall clickCall{"c3", "computer_click", nlohmann::json{{"window_id", token}, {"x", 12}, {"y", 14}}.dump()};
        CLFToolExecutor::PreparedCall pcClick;
        const int confirmsBeforeClick = confirms;
        const int callsBeforeClick = m.backend->callCalls();
        const auto clickPrepared = executor.prepare(clickCall, pcClick);
        expect(clickPrepared.kind == CLFToolExecutor::PrepareOutcome::Kind::Ready);
        expect(pcClick.isCuaTool && pcClick.keyParam == "click window=" + token);
        // prepare 期已确认并立即 Close；尚未 dispatch backend；Attempt 已就绪可被取消。
        expect(confirms == confirmsBeforeClick + 1);
        expect(m.backend->callCalls() == callsBeforeClick);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(pcClick.m_cuaAttempt != nullptr && pcClick.m_cuaAttempt->ready());
        expect(observedAttempt == pcClick.m_cuaAttempt);
        auto clickRun = executor.run(clickCall, pcClick);
        expect(!clickRun.exceptionCaught && clickRun.ok);
        expect(clickRun.resultText.find("dispatched_unverified") != std::string::npos);
        const auto clickJson = nlohmann::json::parse(clickRun.result.m_content);
        expect(clickJson.value("status", "") == "dispatched_unverified");
        expect(clickJson.value("dispatched", false) == true && clickJson.value("uncertain", true) == false);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m.backend->lastMethod() == CLF::CLFCua::CLFCuaMethod::Click);
        expect(m.backend->lastParams().value("x", -1) == 12 &&
               m.backend->lastParams().value("y", -1) == 14);
        expect(m.backend->callCalls() == callsBeforeClick + 1);
        expect(!pcClick.m_cuaAttempt->ready());
    };
    "Screenshot Attempt：prepare确认并Close零dispatch；执行前cancel→cancelled零backend；ready execute捕获Captured且幂等"_test = [] {
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
            const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
                ++confirms;
                expect(request.m_action == "screenshot");
                return CLFCuaConfirmDecision::Allow;
            });
            const int callsBefore = m.backend->callCalls();
            auto attempt = m->prepareScreenshotAttempt(token);
            expect(attempt != nullptr && attempt->ready());
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(!m->inputConfirmationPending());
            const auto cancelled = attempt->cancel();
            expect(!cancelled.m_ok && cancelled.m_errorCode == "CUA_CANCELLED");
            expect(cancelled.m_json.value("status", "") == "cancelled");
            expect(cancelled.m_json.value("dispatched", true) == false);
            expect(cancelled.m_json.value("uncertain", true) == false);
            expect(cancelled.m_json.value("action", "") == "screenshot");
            expect(!attempt->ready() && attempt->cancelRequested());
            expect(attempt->execute().m_json == cancelled.m_json);
            expect(attempt->execute().m_json == cancelled.m_json);
            expect(m.backend->callCalls() == callsBefore && m.backend->cancelCalls() == 0);
            expect(m->snapshot().m_deniedCount == 0u);
        }
        {
            ManagerFixture m;
            expect(m->on().m_ok);
            expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
            m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
            const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                return CLFCuaConfirmDecision::Allow;
            });
            m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/shot-attempt.png")));
            const int callsBefore = m.backend->callCalls();
            auto attempt = m->prepareScreenshotAttempt(token);
            expect(attempt != nullptr && attempt->ready());
            expect(confirms == 1 && m.backend->callCalls() == callsBefore);
            expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
            auto result = attempt->execute();
            expect(result.m_ok && result.m_json.value("status", "") == "captured");
            expect(confirms == 1 && m.backend->callCalls() == callsBefore + 1);
            expect(!attempt->ready());
            const auto obs = m->observation();
            expect(obs.m_state == CLFComputerUseObservationState::Captured);
            expect(obs.m_captureSeq == 1u && obs.m_pngPath == "C:/private/shot-attempt.png");
            expect(obs.m_shotWidth == 800 && obs.m_shotHeight == 600 && obs.m_dpi == 144);
            expect(attempt->execute().m_json == result.m_json);
            expect(attempt->cancel().m_json == result.m_json);
            expect(m.backend->callCalls() == callsBefore + 1);
        }
    };

    "Screenshot F12 pending Cancel：inputConfirmationPending=true→Cancel不拉黑token/零backend；之后同token可重拍"_test = [] {
        ManagerFixture m;
        const ArmedFixture a = armWindow(m, 32);
        int confirms = 0;
        bool pendingSeen = false;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
            ++confirms;
            pendingSeen = m->inputConfirmationPending();
            expect(request.m_action == "screenshot");
            return CLFCuaConfirmDecision::Cancel;
        });
        const int callsBefore = m.backend->callCalls();
        const std::uint64_t seqBefore = m->observation().m_captureSeq;
        auto attempt = m->prepareScreenshotAttempt(a.token);
        expect(attempt != nullptr && !attempt->ready());
        expect(confirms == 1 && pendingSeen && !m->inputConfirmationPending());
        expect(m.backend->callCalls() == callsBefore);
        expect(m->snapshot().m_deniedCount == 0u);
        const auto cancelled = attempt->execute();
        expect(cancelled.m_errorCode == "CUA_CANCELLED");
        expect(cancelled.m_json.value("status", "") == "cancelled");
        expect(cancelled.m_json.value("dispatched", true) == false);
        expect(cancelled.m_json.value("uncertain", true) == false);
        expect(attempt->execute().m_json == cancelled.m_json);
        expect(m.backend->callCalls() == callsBefore);
        // Cancel 不等于 Deny：同 token 可重新确认截图，旧 Armed 被新采集替换，seq 单调。
        m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/after-f12-shot-cancel.png")));
        auto retry = m->prepareScreenshotAttempt(a.token);
        expect(retry != nullptr && retry->ready());
        const auto captured = retry->execute();
        expect(captured.m_ok && captured.m_json.value("status", "") == "captured");
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);
        expect(m->observation().m_captureSeq == seqBefore + 1u);
        expect(m->snapshot().m_deniedCount == 0u);
    };

    "Screenshot Attempt在途cancel：转发backend.cancelActive恰1次；helper CANCELLED终态保留、不安装假Captured"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
        int confirms = 0;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
            ++confirms;
            expect(request.m_action == "screenshot");
            return CLFCuaConfirmDecision::Allow;
        });
        m.backend->resetCallState();
        m.backend->blockCall(true);
        m.backend->enqueueCall(scriptedError("CUA_CANCELLED", "capture cancelled in flight", false, true));
        const int callsBefore = m.backend->callCalls();
        auto attempt = m->prepareScreenshotAttempt(token);
        expect(attempt != nullptr && attempt->ready());
        expect(confirms == 1 && m.backend->callCalls() == callsBefore);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(!m->inputConfirmationPending());
        CLFComputerUseToolResult executed;
        std::thread worker([&] { executed = attempt->execute(); });
        expect(m.backend->waitCallEntered());
        const auto pending = attempt->cancel();
        expect(!pending.m_ok && pending.m_errorCode == "CUA_CANCELLED");
        expect(pending.m_json.value("status", "") == "uncertain");
        expect(pending.m_json.contains("dispatched") && pending.m_json["dispatched"].is_null());
        expect(pending.m_json.value("action", "") == "screenshot");
        expect(attempt->cancelRequested());
        expect(eventually([&] { return m.backend->cancelCalls() == 1; }));
        expect(attempt->cancel().m_errorCode == "CUA_CANCELLED");
        expect(m.backend->cancelCalls() == 1);
        m.backend->releaseCall();
        worker.join();
        expect(!executed.m_ok && executed.m_errorCode == "CUA_CANCELLED");
        expect(executed.m_json.value("status", "") == "error");
        expect(executed.m_json.value("error_code", "") == "CUA_CANCELLED");
        expect(m.backend->callCalls() == callsBefore + 1);
        expect(m.backend->cancelCalls() == 1);
        expect(!attempt->ready());
        expect(attempt->execute().m_json == executed.m_json);
        expect(attempt->cancel().m_json == executed.m_json);
        // helper 已取消：不安装任何 Captured 假图，Manager 仍 Ready 且 token 未拉黑。
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->state() == CLFComputerUseState::Ready);
        expect(m->snapshot().m_deniedCount == 0u);
        m.backend->blockCall(false);
    };

    "Attempt：prepare期确认并Close零dispatch；执行前cancel→cancelled零backend；denied Attempt幂等错误"_test = [] {
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 21);
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                return CLFCuaConfirmDecision::Allow;
            });
            const int callsBefore = m.backend->callCalls();
            auto attempt = m->prepareInputAttempt("click", a.token, nlohmann::json{{"x", 1}, {"y", 2}}, 21);
            expect(attempt != nullptr);
            if (attempt) {
                expect(attempt->ready() && !attempt->cancelRequested());
                expect(confirms == 1 && m.backend->callCalls() == callsBefore);
                expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
                expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
                const auto cancelled = attempt->cancel();
                expect(!cancelled.m_ok && cancelled.m_errorCode == "CUA_CANCELLED");
                expect(cancelled.m_json.value("status", "") == "cancelled");
                expect(cancelled.m_json.value("dispatched", true) == false);
                expect(cancelled.m_json.value("uncertain", true) == false);
                expect(cancelled.m_json.value("action", "") == "click");
                expect(!attempt->ready() && attempt->cancelRequested());
                const auto executeAfterCancel = attempt->execute();
                expect(executeAfterCancel.m_errorCode == "CUA_CANCELLED");
                expect(executeAfterCancel.m_json == cancelled.m_json);
                expect(attempt->execute().m_json == cancelled.m_json); // 幂等，不 dispatch 第二次
                expect(attempt->cancel().m_json == cancelled.m_json);
                expect(m.backend->callCalls() == callsBefore);
                expect(m.backend->cancelCalls() == 0);
            }
        }
        {
            ManagerFixture m;
            const ArmedFixture a = armWindow(m, 22);
            int confirms = 0;
            m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
                ++confirms;
                return CLFCuaConfirmDecision::Deny;
            });
            const int callsBefore = m.backend->callCalls();
            auto attempt = m->prepareInputAttempt("type_text", a.token, nlohmann::json{{"text", "ABCD"}}, 22);
            expect(attempt != nullptr);
            if (attempt) {
                expect(!attempt->ready());
                expect(confirms == 1 && m.backend->callCalls() == callsBefore);
                expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
                expect(m->snapshot().m_deniedCount == 1u);
                const auto first = attempt->execute();
                expect(!first.m_ok && first.m_errorCode == "CUA_ACCESS_DENIED");
                expect(attempt->execute().m_json == first.m_json);
                expect(first.m_json.dump().find("ABCD") == std::string::npos);
                expect(m.backend->callCalls() == callsBefore);
            }
            const auto again = m->prepareInputAttempt("press_key", a.token, nlohmann::json{{"key", "Delete"}}, 22);
            expect(again != nullptr && !again->ready() && confirms == 1);
            if (again) expect(again->execute().m_errorCode == "CUA_ACCESS_DENIED");
            expect(m.backend->callCalls() == callsBefore);
        }
    };

    "Attempt：run期在途cancel转发backend.cancelActive一次；helper真实partial CANCELLED终态保留；execute幂等"_test = [] {
        ManagerFixture m;
        const ArmedFixture a = armWindow(m, 23);
        int confirms = 0;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
            ++confirms;
            return CLFCuaConfirmDecision::Allow;
        });
        auto reply = scriptedError("CUA_CANCELLED", "cancelled partial", false, true);
        reply.m_dispatched = true;
        reply.m_uncertain = true;
        reply.m_sentUtf16Units = 2;
        m.backend->resetCallState();
        m.backend->blockCall(true);
        m.backend->enqueueCall(reply);
        const int callsBefore = m.backend->callCalls();
        auto attempt = m->prepareInputAttempt("type_text", a.token, nlohmann::json{{"text", "ABCD"}}, 23);
        expect(attempt != nullptr && attempt->ready());
        expect(confirms == 1 && m.backend->callCalls() == callsBefore);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        CLFComputerUseToolResult executed;
        std::thread worker([&] { executed = attempt->execute(); });
        expect(m.backend->waitCallEntered());
        const auto pending = attempt->cancel();
        expect(!pending.m_ok && pending.m_errorCode == "CUA_CANCELLED");
        expect(pending.m_json.value("status", "") == "uncertain");
        expect(pending.m_json.contains("dispatched") && pending.m_json["dispatched"].is_null());
        expect(pending.m_json.value("uncertain", false) == true);
        expect(attempt->cancelRequested());
        expect(eventually([&] { return m.backend->cancelCalls() == 1; }));
        expect(attempt->cancel().m_errorCode == "CUA_CANCELLED");
        expect(m.backend->cancelCalls() == 1);
        m.backend->releaseCall();
        worker.join();
        expect(!executed.m_ok && executed.m_errorCode == "CUA_CANCELLED");
        expect(executed.m_json.value("status", "") == "partial");
        expect(executed.m_json.value("dispatched", false) == true);
        expect(executed.m_json.value("uncertain", false) == true);
        expect(executed.m_json.value("sent_utf16_units", 0) == 2);
        expect(executed.m_json.dump().find("ABCD") == std::string::npos);
        expect(!attempt->ready());
        expect(attempt->execute().m_json == executed.m_json);
        expect(attempt->cancel().m_json == executed.m_json);
        expect(m.backend->callCalls() == callsBefore + 1);
        expect(m.backend->cancelCalls() == 1);
        m.backend->blockCall(false);
    };

    "Attempt：F12 pending confirm→Cancel：不拉黑token、观察Close、not-ready CUA_CANCELLED cancelled；同token可重拍"_test = [] {
        ManagerFixture m;
        const ArmedFixture a = armWindow(m, 31);
        bool pendingSeen = false;
        int confirms = 0;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest&) {
            ++confirms;
            pendingSeen = m->inputConfirmationPending();
            return CLFCuaConfirmDecision::Cancel;
        });
        const int callsBefore = m.backend->callCalls();
        const std::uint64_t seqBefore = m->observation().m_captureSeq;
        auto attempt = m->prepareInputAttempt("click", a.token, nlohmann::json{{"x", 1}, {"y", 1}}, 31);
        expect(attempt != nullptr && !attempt->ready());
        expect(confirms == 1 && pendingSeen);
        expect(!m->inputConfirmationPending());
        expect(m.backend->callCalls() == callsBefore);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_deniedCount == 0u);
        if (attempt) {
            const auto result = attempt->execute();
            expect(!result.m_ok && result.m_errorCode == "CUA_CANCELLED");
            expect(result.m_json.value("status", "") == "cancelled");
            expect(result.m_json.value("dispatched", true) == false);
            expect(result.m_json.value("uncertain", true) == false);
            expect(attempt->execute().m_json == result.m_json);
            expect(m.backend->callCalls() == callsBefore);
        }
        // Cancel 不等于 Deny：该 token 未被拉黑，重新截图仍可成功并继续递增 captureSeq。
        m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/after-f12-cancel.png")));
        const auto recaptured = m->screenshot(a.token);
        expect(recaptured.m_ok);
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);
        expect(m->observation().m_captureSeq == seqBefore + 1u);
        expect(m->snapshot().m_deniedCount == 0u);
    };

    "接线：AgentLoop setImageInputEnabled/setModelName 自动同步Manager gate并关闭Captured/Armed；重开后可重拍"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const std::string token = m->listWindows().m_json["windows"][0]["window_id"].get<std::string>();
        m->setConfirmHandler([](const CLFComputerUseConfirmRequest&) { return CLFCuaConfirmDecision::Allow; });
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/gate-sync-1.png")));
        expect(m->screenshot(token).m_ok);
        const auto first = m->observation();
        expect(first.m_state == CLFComputerUseObservationState::Captured && first.m_captureSeq == 1u);

        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        CLFAgentLoop agent(config);
        agent.setComputerUseManager(&*m);
        expect(agent.getComputerUseManager() == &*m);
        // /vision off：AgentLoop setter 必须自动同步 Manager vision gate 并清观察。
        agent.setImageInputEnabled(false);
        expect(!agent.isImageInputEnabled());
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        const int callsBeforeRejected = m.backend->callCalls();
        const auto visionOff = m->screenshot(token);
        expect(!visionOff.m_ok && visionOff.m_errorCode == "CUA_VISION_OFF");
        expect(m.backend->callCalls() == callsBeforeRejected);
        agent.setImageInputEnabled(true);
        expect(agent.isImageInputEnabled());
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/gate-sync-2.png")));
        expect(m->screenshot(token).m_ok);
        const auto second = m->observation();
        expect(second.m_state == CLFComputerUseObservationState::Captured && second.m_captureSeq == 2u);
        m->onImagesDelivered(cuaManifest(m->snapshot().m_generation, second.m_captureSeq, second.m_pngPath,
                                          second.m_pngSizeBytes), 123);
        expect(m->observation().m_state == CLFComputerUseObservationState::Armed);
        // /model 切换到非视觉模型：自动 model gate=false + Close Armed。
        agent.setModelName("plain-no-vision");
        expect(!agent.isVisionCapableModel());
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_observationState == CLFComputerUseObservationState::Closed);
        const auto modelOff = m->screenshot(token);
        expect(!modelOff.m_ok && modelOff.m_errorCode == "CUA_MODEL_UNSUPPORTED");
        // 切回视觉模型后允许新采集，captureSeq 单调继续（不清零/不复活旧观察）。
        agent.setModelName("deepseek-flash");
        expect(agent.isVisionCapableModel());
        m.backend->enqueueCall(scriptedOk(screenshotResult("C:/private/gate-sync-3.png")));
        expect(m->screenshot(token).m_ok);
        expect(m->observation().m_state == CLFComputerUseObservationState::Captured);
        expect(m->observation().m_captureSeq == 3u);
    };

    "EX-07/08：CUA确认提示安全渲染：动作类别/脱敏标题/应用/PID；控制符中和；无正文/按键/opaque token"_test = [] {
        CLFComputerUseConfirmRequest req;
        req.m_windowToken = "secret-window-token-012345abcdef:7";
        req.m_title = "Alpha\nFAKE\x1b[31m\n允许所有操作";
        req.m_app = "alpha.exe\r\nFAKE-APP";
        req.m_pid = 111;
        req.m_action = "type_text";
        const std::string prompt = formatComputerUseConfirmPrompt(req);
        expect(prompt.find("输入文本") != std::string::npos);
        expect(prompt.find("Alpha?FAKE?[31m?允许所有操作") != std::string::npos);
        expect(prompt.find("alpha.exe??FAKE-APP") != std::string::npos);
        expect(prompt.find("PID 111") != std::string::npos);
        expect(prompt.find("仅本次") != std::string::npos);
        expect(prompt.find("重新截图") != std::string::npos);
        expect(prompt.find('\x1b') == std::string::npos);
        expect(prompt.find(req.m_windowToken) == std::string::npos);
        expect(prompt.find("TOPSECRET") == std::string::npos);
        const std::map<std::string, std::string> verbs{
            {"screenshot", "截取"}, {"click", "点击"}, {"scroll", "滚动"},
            {"press_key", "单个按键"}, {"teleport", "执行一次电脑操作"}};
        for (const auto& [action, verb] : verbs) {
            req.m_action = action;
            expect(formatComputerUseConfirmPrompt(req).find(verb) != std::string::npos);
        }
        req.m_action = "type_text";
        req.m_title = std::string(300, 'X');
        req.m_app.clear();
        const std::string bounded = formatComputerUseConfirmPrompt(req);
        expect(bounded.find(std::string(121, 'X')) == std::string::npos);
        expect(bounded.find("(未知)") != std::string::npos);
        req.m_title.clear();
        expect(formatComputerUseConfirmPrompt(req).find("(无标题)") != std::string::npos);
    };

    "真实AgentLoop多模态工具链：模型screenshot→工具结果带tag图片→下一请求manifest自动Armed→click→最终答复"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->enqueueCall(scriptedOk(oneWindowListResult()));
        const auto listed = m->listWindows();
        expect(listed.m_ok);
        const std::string token = listed.m_json["windows"][0]["window_id"].get<std::string>();
        std::vector<std::string> actions;
        m->setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
            actions.push_back(request.m_action);
            return CLFCuaConfirmDecision::Allow;
        });

        auto mock = std::make_shared<ScriptedCuaHttp>();
        mock->push(cuaToolCallBody("computer_screenshot", "call-shot", nlohmann::json{{"window_id", token}}));
        mock->push(cuaToolCallBody("computer_click", "call-click",
                                   nlohmann::json{{"window_id", token}, {"x", 9}, {"y", 11}}));
        mock->push(cuaStopBody("CUA完成"));
        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        config.m_imageInput = true;
        config.m_stream = false;
        config.m_modelName = "deepseek-flash";
        config.m_maxToolCallIterations = 12;
        CLFAgentLoop agent(config, mock);
        agent.setComputerUseManager(&*m);
        agent.setImageDeliveryObserver(&*m);
        CLF::CLFTools::registerComputerUseTools(agent, &*m, true);
        expect(agent.isImageInputEnabled() && agent.isVisionCapableModel());
        const std::filesystem::path shotPath =
            std::filesystem::temp_directory_path() / "clf_qa_cua_agentloop_shot.png";
        {
            std::ofstream file(shotPath, std::ios::binary | std::ios::trunc);
            const std::string bytes = std::string("\x89PNG\r\n\x1a\n", 8) + "img";
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        m.backend->enqueueCall(scriptedOk(screenshotResult(shotPath.string())));
        m.backend->enqueueCall(scriptedOk(nlohmann::json{{"status", "ok"}, {"processed", 2}}));

        const std::string finalText = agent.runTurn("请操作窗口");
        expect(finalText.find("CUA完成") != std::string::npos);
        expect(mock->bodies.size() == 3u);
        expect(actions.size() == 2u);
        std::error_code ec;
        std::filesystem::remove(shotPath, ec);
        if (actions.size() == 2u) {
            expect(actions[0] == "screenshot" && actions[1] == "click");
        }
        // 第二轮请求（screenshot 工具结果之后）真实携带 PNG 图片；这是 manifest 交付证据。
        if (mock->bodies.size() >= 2u) {
            expect(mock->bodies[1].find("image_url") != std::string::npos ||
                   mock->bodies[1].find("data:image/png;base64,") != std::string::npos);
        }
        expect(m.backend->lastMethod() == CLF::CLFCua::CLFCuaMethod::Click);
        expect(m.backend->lastParams().value("x", -1) == 9 &&
               m.backend->lastParams().value("y", -1) == 11);
        expect(m->observation().m_state == CLFComputerUseObservationState::Closed);
        expect(m->snapshot().m_deniedCount == 0u);
    };

#ifdef _WIN32
    "真实集成（_WIN32）：Manager+真实CLFCuaClientBackend+真实helper：list→截图→manifest Armed→click/type/press/scroll→off清理"_test = [] {
        {
            std::lock_guard<std::mutex> lk(g_realMu);
            g_realText.clear();
            g_realMouseDowns = g_realKeyDowns = g_realWheels = g_realLastWheelDelta = 0;
        }
        RealManagerWindow window;
        expect(window.m_hwnd != nullptr);
        if (!window.m_hwnd) return;
        std::string titleNarrow;
        for (wchar_t c : window.m_title) titleNarrow.push_back(static_cast<char>(c));
        auto backend = std::make_shared<CLFComputerUseClientBackend>();
        CLFComputerUseManager manager(backend);
        manager.setMasterEnabled(true);
        manager.setModelVisionCapable(true);
        manager.setVisionEnabled(true);
        manager.setHelperPresent(true);
        expect(manager.on().m_ok);
        expect(eventually([&] { return manager.state() == CLFComputerUseState::Ready; }, 8000));
        expect(manager.helperVersion().find("cua-helper-") == 0u);
        expect(backend->client().ready());

        std::string token;
        for (int attempt = 0; attempt < 30 && token.empty(); ++attempt) {
            const auto listed = manager.listWindows();
            expect(listed.m_ok);
            if (!listed.m_ok) break;
            for (const auto& w : listed.m_json["windows"]) {
                if (w.value("title", "") == titleNarrow) {
                    token = w.value("window_id", "");
                    expect(w.value("app", "").find("qa_CLFComputerUseManager") != std::string::npos);
                    expect(w.value("client_width", 0) > 0 && w.value("client_height", 0) > 0);
                    break;
                }
            }
            if (token.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        expect(!token.empty());
        if (!token.empty()) {
            expect(token.find("0x") == std::string::npos);
            int confirms = 0;
            std::vector<std::string> actions;
            manager.setConfirmHandler([&](const CLFComputerUseConfirmRequest& request) {
                ++confirms;
                actions.push_back(request.m_action);
                return CLFCuaConfirmDecision::Allow;
            });
            const auto shot = manager.screenshot(token);
            expect(shot.m_ok && shot.m_json.value("status", "") == "captured");
            const auto observation1 = manager.observation();
            expect(observation1.m_state == CLFComputerUseObservationState::Captured);
            expect(observation1.m_captureSeq == 1u);
            expect(std::filesystem::exists(std::filesystem::path(observation1.m_pngPath)));
            expect(observation1.m_pngSizeBytes > 0u && observation1.m_pngSizeBytes <= 4u * 1024u * 1024u);
            expect(observation1.m_shotWidth > 0 && observation1.m_shotHeight > 0);
            expect(observation1.m_clientWidth > 0 && observation1.m_clientHeight > 0);
            expect(observation1.m_dpi > 0);
            expect(manager.snapshot().m_generation == 1u);
            expect(manager.snapshot().m_observationState == CLFComputerUseObservationState::Captured);
            const std::uint64_t generation = manager.snapshot().m_generation;
            const std::string firstPath = observation1.m_pngPath;
            manager.onImagesDelivered(
                cuaManifest(generation, observation1.m_captureSeq, observation1.m_pngPath,
                            observation1.m_pngSizeBytes), 41);
            expect(manager.observation().m_state == CLFComputerUseObservationState::Armed);
            expect(manager.observation().m_boundResponseId == 41u);

            const auto click = manager.input("click", token, nlohmann::json{{"x", 20}, {"y", 20}}, 41);
            expect(click.m_ok && click.m_json.value("status", "") == "dispatched_unverified");
            {
                std::lock_guard<std::mutex> lk(g_realMu);
                expect(g_realMouseDowns >= 1);
            }
            expect(manager.observation().m_state == CLFComputerUseObservationState::Closed);

            const auto armNext = [&](std::uint64_t responseId, std::string* pathOut) {
                const auto nextShot = manager.screenshot(token);
                expect(nextShot.m_ok && nextShot.m_json.value("status", "") == "captured");
                if (!nextShot.m_ok) return false;
                const auto obs = manager.observation();
                if (pathOut) *pathOut = obs.m_pngPath;
                manager.onImagesDelivered(cuaManifest(generation, obs.m_captureSeq, obs.m_pngPath, obs.m_pngSizeBytes),
                                          responseId);
                return manager.observation().m_state == CLFComputerUseObservationState::Armed &&
                       manager.observation().m_boundResponseId == responseId;
            };
            expect(armNext(42, nullptr));
            const auto typed = manager.input("type_text", token, nlohmann::json{{"text", "Hi你"}}, 42);
            expect(typed.m_ok && typed.m_json.value("status", "") == "dispatched_unverified");
            {
                std::lock_guard<std::mutex> lk(g_realMu);
                expect(g_realText == L"Hi\u4F60");
            }
            expect(armNext(43, nullptr));
            const auto key = manager.input("press_key", token, nlohmann::json{{"key", "delete"}}, 43);
            expect(key.m_ok);
            {
                std::lock_guard<std::mutex> lk(g_realMu);
                expect(g_realKeyDowns >= 1);
            }
            std::string lastPath;
            expect(armNext(44, &lastPath));
            const auto scroll = manager.input("scroll", token,
                                              nlohmann::json{{"x", 20}, {"y", 20}, {"delta_x", 0}, {"delta_y", 2}}, 44);
            expect(scroll.m_ok && scroll.m_json.value("status", "") == "dispatched_unverified");
            {
                std::lock_guard<std::mutex> lk(g_realMu);
                expect(g_realWheels >= 1);
                expect(g_realLastWheelDelta == 240);
            }
            expect(manager.observation().m_state == CLFComputerUseObservationState::Closed);
            expect(confirms == 8);
            expect(actions.size() == 8u);
            if (actions.size() == 8u) {
                expect(actions[0] == "screenshot" && actions[1] == "click");
                expect(actions[2] == "screenshot" && actions[3] == "type_text");
                expect(actions[4] == "screenshot" && actions[5] == "press_key");
                expect(actions[6] == "screenshot" && actions[7] == "scroll");
            }
            expect(manager.snapshot().m_deniedCount == 0u);
            expect(manager.requestOff().m_ok);
            expect(eventually([&] { return manager.state() == CLFComputerUseState::Disabled; }, 8000));
            expect(backend->client().state() == CLF::CLFCua::CLFCuaClientState::Stopped);
            expect(!std::filesystem::exists(std::filesystem::path(firstPath)));
            expect(!std::filesystem::exists(std::filesystem::path(lastPath)));
        }
    };
#endif
};

int main() {
#ifdef _WIN32
    // 夹具进程与 helper 同为 Per-Monitor v2，保证 ClientToScreen/adapter scroll 坐标一致。
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    const auto setContext = user32 ? reinterpret_cast<SetProcessDpiAwarenessContextFn>(
                                         GetProcAddress(user32, "SetProcessDpiAwarenessContext"))
                                   : nullptr;
    if (setContext) (void)setContext(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4)));
#endif
}
