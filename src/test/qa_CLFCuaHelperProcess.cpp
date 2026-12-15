// qa_CLFCuaHelperProcess.cpp — 真实 CLFCuaHelper.exe 匿名管道 stdio 自动化 smoke（C-low）

#include <boost/ut.hpp>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstring>
#include <atomic>
#include <future>
#include <mutex>
#include <thread>
#include <string>
#include <vector>
#include <filesystem>
#include "CLFComputerUse/CLFCuaProtocol.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;
namespace {
std::wstring helperExe() {
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::filesystem::path p(self);
    return (p.parent_path() / L"CLFCuaHelper.exe").wstring();
}
bool writeAll(HANDLE h, const std::vector<std::uint8_t>& b) {
    DWORD off = 0;
    while (off < b.size()) { DWORD w = 0; if (!WriteFile(h, b.data() + off, static_cast<DWORD>(b.size() - off), &w, nullptr) || w == 0) return false; off += w; }
    return true;
}
bool readExact(HANDLE h, void* out, DWORD n) {
    DWORD off = 0;
    while (off < n) { DWORD r = 0; if (!ReadFile(h, static_cast<char*>(out) + off, n - off, &r, nullptr) || r == 0) return false; off += r; }
    return true;
}
bool sendReq(HANDLE in, std::uint64_t id, CLFCuaMethod m, const nlohmann::json& params) {
    std::vector<std::uint8_t> out; std::string err;
    return encodeRequest(id, m, params, out, err) && writeAll(in, out);
}
CLFDecodeResult recvResp(HANDLE out) {
    std::uint32_t len = 0;
    if (!readExact(out, &len, 4) || len == 0 || len > kMaxResponseBytes) return {};
    std::vector<char> b(4 + len);
    std::memcpy(b.data(), &len, 4);
    if (!readExact(out, b.data() + 4, len)) return {};
    return decodeFrame(std::string_view(b.data(), b.size()));
}
HANDLE g_busyEntered = nullptr;
std::mutex g_rawCharsMutex;
std::wstring g_rawChars;
LRESULT CALLBACK busyCharWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) {
        {
            std::lock_guard<std::mutex> lock(g_rawCharsMutex);
            g_rawChars.push_back(static_cast<wchar_t>(wp));
        }
        SetEvent(g_busyEntered);
        Sleep(80);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}
suite qa_CLFCuaHelperProcess = [] {
    "真实helper经匿名管道：hello符合协议/list_windows/shutdown exit0/PID临时目录清理"_test = [] {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE inR = nullptr, inW = nullptr, outR = nullptr, outW = nullptr;
        expect(CreatePipe(&inR, &inW, &sa, 0));
        expect(CreatePipe(&outR, &outW, &sa, 0));
        wchar_t tempPath[MAX_PATH]{}; GetTempPathW(MAX_PATH, tempPath);
        const std::wstring stderrPath = std::wstring(tempPath) +
            L"clf_cua_helper_stderr_" + std::to_wstring(GetCurrentProcessId()) + L".log";
        HANDLE errLog = CreateFileW(stderrPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        expect(errLog != INVALID_HANDLE_VALUE);
        STARTUPINFOW si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = inR; si.hStdOutput = outW; si.hStdError = errLog;
        PROCESS_INFORMATION pi{};
        std::wstring cmd = helperExe();
        const BOOL created = CreateProcessW(cmd.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                            nullptr, nullptr, &si, &pi);
        expect(created != 0);
        if (!created) { CloseHandle(inR); CloseHandle(inW); CloseHandle(outR); CloseHandle(outW); return; }
        CloseHandle(pi.hThread);
        CloseHandle(inR); CloseHandle(outW);
        expect(sendReq(inW, 1, CLFCuaMethod::Hello, nlohmann::json::object()));
        const auto hello = recvResp(outR);
        expect(hello.m_status == CLFDecodeStatus::Ok && hello.m_frame.m_isResponse && hello.m_frame.m_ok);
        std::string verr;
        expect(validateHelloResult(hello.m_frame.m_result, verr));
        expect(hello.m_frame.m_result["helperVersion"] == "cua-helper-0.1-c-low");
        g_busyEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const auto cls = L"CLFCuaRawBusyProbe_" + std::to_wstring(GetCurrentProcessId());
        std::promise<std::pair<HWND, DWORD>> ready;
        std::thread pump([&]() {
            HINSTANCE inst = GetModuleHandleW(nullptr);
            WNDCLASSW wc{}; wc.lpfnWndProc = busyCharWndProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
            RegisterClassW(&wc);
            HWND h = CreateWindowExW(0, cls.c_str(), L"raw busy target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h);
            ready.set_value({h, GetCurrentThreadId()});
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            UnregisterClassW(cls.c_str(), inst);
        });
        const auto [target, tid] = ready.get_future().get();
        expect(target != nullptr && g_busyEntered);
        wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
        std::string wid; for (wchar_t c : std::wstring(idbuf)) wid.push_back(static_cast<char>(c));
        const std::wstring sentinelText = L"S3cr3t-秘密-Z9"; // 12 UTF-16 code units；含中文哨兵
        const std::string sentinelUtf8 = "S3cr3t-秘密-Z9";
        {
            std::lock_guard<std::mutex> lock(g_rawCharsMutex);
            g_rawChars.clear();
        }
        expect(sendReq(inW, 10, CLFCuaMethod::TypeText, nlohmann::json{{"window_id", wid}, {"text", sentinelUtf8}}));
        expect(WaitForSingleObject(g_busyEntered, 2000) == WAIT_OBJECT_0);
        expect(sendReq(inW, 11, CLFCuaMethod::ListWindows, nlohmann::json::object()));
        const auto busy = recvResp(outR);
        expect(busy.m_status == CLFDecodeStatus::Ok && busy.m_frame.m_id == 11u);
        expect(!busy.m_frame.m_ok && busy.m_frame.m_error.m_code == "CUA_BUSY");
        expect(busy.m_frame.m_error.m_message.empty());
        expect(!busy.m_frame.m_error.m_dispatched && !busy.m_frame.m_error.m_uncertain);
        const auto typed = recvResp(outR);
        expect(typed.m_status == CLFDecodeStatus::Ok && typed.m_frame.m_id == 10u && typed.m_frame.m_ok);
        if (typed.m_status == CLFDecodeStatus::Ok && typed.m_frame.m_ok)
            expect(typed.m_frame.m_result.value("sent_utf16_units", -1) == 12);
        // HT-08：目标实际收到完整 UTF-16 哨兵；响应 JSON 不回显正文；stderr 独立文件最终为空。
        {
            std::lock_guard<std::mutex> lock(g_rawCharsMutex);
            expect(g_rawChars == sentinelText);
        }
        expect(typed.m_frame.m_result.dump().find(sentinelUtf8) == std::string::npos);
        expect(typed.m_frame.m_result.dump().find("S3cr3t") == std::string::npos);

        // 非法控制字符：前置拒绝、零新增 WM_CHAR、错误 message 不回显正文哨兵。
        const std::string rejectedSentinel = "TopS3cret\n不能回显";
        expect(sendReq(inW, 13, CLFCuaMethod::TypeText, nlohmann::json{{"window_id", wid}, {"text", rejectedSentinel}}));
        const auto badType = recvResp(outR);
        expect(badType.m_status == CLFDecodeStatus::Ok && badType.m_frame.m_id == 13u);
        expect(!badType.m_frame.m_ok && badType.m_frame.m_error.m_code == "CUA_INPUT_UNSUPPORTED");
        expect(badType.m_frame.m_error.m_message.find("TopS3cret") == std::string::npos);
        expect(badType.m_frame.m_error.m_message.find("不能回显") == std::string::npos);
        {
            std::lock_guard<std::mutex> lock(g_rawCharsMutex);
            expect(g_rawChars == sentinelText);
        }
        PostThreadMessageW(tid, WM_QUIT, 0, 0); pump.join();
        CloseHandle(g_busyEntered); g_busyEntered = nullptr;
        expect(sendReq(inW, 2, CLFCuaMethod::ListWindows, nlohmann::json::object()));
        const auto wins = recvResp(outR);
        expect(wins.m_status == CLFDecodeStatus::Ok && wins.m_frame.m_ok);
        expect(wins.m_frame.m_result.value("windows", nlohmann::json::array()).is_array());
        // 已正常结算的普通请求再收到取消：独立id ack必须如实already_settled，不改变旧结果。
        expect(sendReq(inW, 12, CLFCuaMethod::Cancel, nlohmann::json{{"target_id", 2}}));
        const auto lateCancel = recvResp(outR);
        expect(lateCancel.m_status == CLFDecodeStatus::Ok && lateCancel.m_frame.m_id == 12u && lateCancel.m_frame.m_ok);
        expect(!lateCancel.m_frame.m_result.value("accepted", true));
        expect(lateCancel.m_frame.m_result.value("reason", std::string()) == "already_settled");
        expect(sendReq(inW, 3, CLFCuaMethod::Click, nlohmann::json{{"window_id", "0x1"}, {"x", 1}, {"y", 1}}));
        const auto bad = recvResp(outR);
        expect(bad.m_frame.m_isResponse && !bad.m_frame.m_ok && bad.m_frame.m_error.m_code == "CUA_INVALID_PARAMS");
        expect(sendReq(inW, 4, CLFCuaMethod::Shutdown, nlohmann::json::object()));
        const auto bye = recvResp(outR);
        expect(bye.m_frame.m_ok && bye.m_frame.m_result["status"] == "bye");
        CloseHandle(inW);
        const DWORD wait = WaitForSingleObject(pi.hProcess, 5000);
        expect(wait == WAIT_OBJECT_0);
        DWORD exitCode = 0; GetExitCodeProcess(pi.hProcess, &exitCode);
        expect(exitCode == 0);
        // stderr 不得混入协议 stdout；正常路径诊断日志为空且独立文件。
        LARGE_INTEGER errSize{};
        expect(GetFileSizeEx(errLog, &errSize) && errSize.QuadPart == 0);
        CloseHandle(errLog);
        DeleteFileW(stderrPath.c_str());
        CloseHandle(outR); CloseHandle(pi.hProcess);
        wchar_t local[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) > 0) {
            const auto root = std::filesystem::path(local) / L"CLFCode" / L"cua";
            const std::wstring prefix = std::to_wstring(pi.dwProcessId) + L"-";
            int leaks = 0;
            std::error_code ec;
            if (std::filesystem::exists(root, ec))
                for (const auto& e : std::filesystem::directory_iterator(root, ec))
                    if (e.path().filename().wstring().rfind(prefix, 0) == 0) ++leaks;
            expect(leaks == 0);
        }
    };
};
int main() {}
