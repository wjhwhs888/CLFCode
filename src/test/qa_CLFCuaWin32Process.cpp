// qa_CLFCuaWin32Process.cpp — 真实父侧 CreateProcessW/匿名管道/Job 进程测试

#include <boost/ut.hpp>
#include <filesystem>
#include <future>
#include <mutex>
#include <thread>
#include <string>
#include "CLFComputerUse/CLFCuaWin32Process.hpp"
using namespace boost::ut;
using namespace CLF::CLFCua;
namespace {
std::mutex g_typedMutex;
std::wstring g_typed;
struct TypedRecord { UINT msg; WPARAM wp; LPARAM lp; };
std::vector<TypedRecord> g_typedRecords;
LRESULT CALLBACK typingProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) { std::lock_guard<std::mutex> lock(g_typedMutex); g_typed.push_back(static_cast<wchar_t>(wp)); return 0; }
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
        msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP ||
        msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
        std::lock_guard<std::mutex> lock(g_typedMutex); g_typedRecords.push_back({msg, wp, lp}); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
LRESULT CALLBACK slowCharProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) { Sleep(80); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialChars{0};
LRESULT CALLBACK partialTypeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) { if (++g_partialChars == 2) Sleep(1000); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialUps{0};
LRESULT CALLBACK partialClickProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONDOWN) return 0;
    if (msg == WM_LBUTTONUP) { if (++g_partialUps == 1) Sleep(300); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialKeyUps{0};
LRESULT CALLBACK partialKeyProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) return 0;
    if (msg == WM_KEYUP) { if (++g_partialKeyUps == 1) Sleep(300); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialRightUps{0};
LRESULT CALLBACK partialRightProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_RBUTTONDOWN) return 0;
    if (msg == WM_RBUTTONUP) { if (++g_partialRightUps == 1) Sleep(300); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialMiddleUps{0};
LRESULT CALLBACK partialMiddleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MBUTTONDOWN) return 0;
    if (msg == WM_MBUTTONUP) { if (++g_partialMiddleUps == 1) Sleep(300); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialDoubleUps{0};
LRESULT CALLBACK partialDoubleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONDOWN) return 0;
    if (msg == WM_LBUTTONUP) { ++g_partialDoubleUps; return 0; }
    if (msg == WM_LBUTTONDBLCLK) { Sleep(300); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_partialWheels{0};
LRESULT CALLBACK partialScrollProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL) { ++g_partialWheels; Sleep(300); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
std::atomic<int> g_slowKeyDowns{0}, g_slowKeyUps{0};
LRESULT CALLBACK slowKeyDownProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) { ++g_slowKeyDowns; Sleep(300); return 0; }
    if (msg == WM_KEYUP) { ++g_slowKeyUps; return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
HANDLE g_firstCancelChar = nullptr;
std::atomic<int> g_cancelChars{0};
LRESULT CALLBACK cancelableTypeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) {
        if (++g_cancelChars == 1) SetEvent(g_firstCancelChar);
        Sleep(80);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
HANDLE g_cancelClickEvent = nullptr;
std::atomic<int> g_cancelClickDowns{0}, g_cancelClickUps{0}, g_cancelClickDbls{0};
LRESULT CALLBACK cancelableClickProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONDOWN) { if (++g_cancelClickDowns == 1) { SetEvent(g_cancelClickEvent); Sleep(100); } return 0; }
    if (msg == WM_LBUTTONUP) { ++g_cancelClickUps; return 0; }
    if (msg == WM_LBUTTONDBLCLK) { ++g_cancelClickDbls; return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
HANDLE g_cancelKeyEvent = nullptr;
std::atomic<int> g_cancelKeyDowns{0}, g_cancelKeyUps{0};
LRESULT CALLBACK cancelableKeyProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) { if (++g_cancelKeyDowns == 1) { SetEvent(g_cancelKeyEvent); Sleep(100); } return 0; }
    if (msg == WM_KEYUP) { ++g_cancelKeyUps; return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
HANDLE g_cancelWheelEvent = nullptr;
std::atomic<int> g_cancelWheels{0};
LRESULT CALLBACK cancelableScrollProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL) { ++g_cancelWheels; SetEvent(g_cancelWheelEvent); Sleep(100); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}
suite qa_CLFCuaWin32Process = [] {
    "真实父侧 start→hello→list_windows→shutdown；仅list管道继承、同目录exe、正常退出"_test = [] {
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc;
        std::string err;
        expect(proc.start(helper, err));
        if (!proc.running()) return;
        expect(proc.generation() == 1u);
        expect(!proc.faulted() && !proc.ready());
        {
            std::string qerr;
            expect(!proc.sendQueuedRequest(CLFCuaMethod::ListWindows, nlohmann::json::object(), qerr));
            expect(qerr == "not ready");
        }
        {
            CLFCuaFrame early;
            expect(!proc.request(CLFCuaMethod::ListWindows, nlohmann::json::object(), early, err));
            expect(err == "not ready");
        }
        expect(proc.handshake(err));
        expect(proc.ready() && !proc.faulted());
        expect(!proc.handshake(err) && err == "already ready" && proc.ready() && !proc.faulted());
        expect(proc.helperVersion() == "cua-helper-0.1-c-low");
        expect(!proc.sessionLocked());
        {
            std::string qerr;
            expect(!proc.sendQueuedRequest(CLFCuaMethod::Shutdown, nlohmann::json::object(), qerr));
            expect(qerr == "not an ordinary queued method");
        }
        CLFCuaFrame r;
        expect(proc.request(CLFCuaMethod::ListWindows, nlohmann::json::object(), r, err));
        expect(r.m_ok && r.m_id == 2u); expect(r.m_result.contains("windows"));
        expect(proc.shutdown(err));
        expect(!proc.running());
        expect(!proc.faulted() && !proc.ready());
        {
            std::string qerr;
            expect(!proc.sendQueuedRequest(CLFCuaMethod::ListWindows, nlohmann::json::object(), qerr));
            expect(qerr == "not started");
        }
    };
    "Job KILL_ON_JOB_CLOSE：真实helper存活时析构父对象→外部进程句柄观察到终止且Job关闭"_test = [] {
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        HANDLE watched = nullptr;
        DWORD pid = 0;
        {
            CLFCuaWin32HelperProcess proc; std::string err;
            expect(proc.start(helper, err));
            if (!proc.running()) return;
            pid = proc.processId();
            expect(pid != 0u);
            watched = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            expect(watched != nullptr);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err));
            expect(r.m_ok);
            if (watched) expect(WaitForSingleObject(watched, 0) == WAIT_TIMEOUT);
            // 故意不 shutdown；父对象析构关闭 Job → KILL_ON_JOB_CLOSE 终止 helper。
        }
        if (watched) {
            expect(WaitForSingleObject(watched, 3000) == WAIT_OBJECT_0);
            DWORD code = 0; GetExitCodeProcess(watched, &code);
            expect(code != STILL_ACTIVE);
            CloseHandle(watched);
        }
        (void)pid;
    };
    "显式 terminate：未 shutdown 的真实 helper 立即终止并清空 running；重复调用安全"_test = [] {
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(proc.start(helper, err));
        if (!proc.running()) return;
        const DWORD pid = proc.processId();
        HANDLE watched = OpenProcess(SYNCHRONIZE, FALSE, pid);
        expect(watched != nullptr);
        CLFCuaFrame r;
        expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err));
        expect(r.m_ok);
        proc.terminate();
        expect(!proc.running());
        if (watched) {
            expect(WaitForSingleObject(watched, 3000) == WAIT_OBJECT_0);
            CloseHandle(watched);
        }
        proc.terminate();   // 幂等
        expect(!proc.running());
    };
    "真实父Client经helper截图：目标窗口独立线程泵消息；PNG落盘元数据有效，shutdown后文件消失"_test = [] {
        const auto cls = L"CLFCuaPumpShotProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = inst;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1); wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() {
            tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"pumped shot target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 340, 220, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        });
        HWND target = ready.get_future().get();
        expect(target != nullptr);
        Sleep(100);
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(proc.start(helper, err));
        std::string path;
        if (target && proc.running()) {
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err) && r.m_ok);
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            expect(proc.request(CLFCuaMethod::Screenshot, nlohmann::json{{"window_id", id}, {"file_name", "pumped-shot.png"}}, r, err));
            expect(r.m_ok);
            if (r.m_ok) {
                expect(r.m_result["mime"] == "image/png");
                path = r.m_result["path"].get<std::string>();
                std::error_code ec;
                expect(!path.empty() && std::filesystem::exists(std::filesystem::path(path), ec));
                expect(std::filesystem::file_size(std::filesystem::path(path), ec) == r.m_result["size"].get<std::size_t>());
                expect(r.m_result["size"].get<std::size_t>() <= 4u * 1024u * 1024u);
                expect(r.m_result["source_width"].get<int>() > 0 && r.m_result["width"].get<int>() > 0);
            }
            expect(proc.request(CLFCuaMethod::Screenshot, nlohmann::json{{"window_id", id}, {"file_name", "../escape.png"}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_INVALID_PARAMS");
            expect(proc.shutdown(err));
            if (!path.empty()) { std::error_code ec; expect(!std::filesystem::exists(std::filesystem::path(path), ec)); }
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0);
        pump.join();
        UnregisterClassW(cls.c_str(), inst);
    };
    "真实读超时：helper对不泵消息窗口SendMessageTimeoutW阻塞期间，父Peek轮询20ms返回 timeout"_test = [] {
        const auto cls = L"CLFCuaHungProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::thread hung([&]() {
            HWND h = CreateWindowExW(0, cls.c_str(), L"hung target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ready.set_value(h);
            WaitForSingleObject(done, INFINITE);
            if (h) DestroyWindow(h);
        });
        HWND target = ready.get_future().get();
        expect(target != nullptr && done != nullptr);
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(proc.start(helper, err));
        if (target && proc.running()) {
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err) && r.m_ok);
            proc.setReadTimeoutMs(20);
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            const ULONGLONG t0 = GetTickCount64();
            expect(!proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "x"}}, r, err));
            expect(err == "timeout");
            expect(GetTickCount64() - t0 < 2000);
            CLFCuaLateRecovery late;
            const std::uint64_t timedOutId = proc.lastId();
            expect(proc.cancelAfterTimeout(timedOutId, late, err, 2000));
            expect(late.m_targetTerminalReceived);
            expect(!late.m_targetOk);
            expect(late.m_targetErrorCode == "CUA_TIMEOUT");
            expect(late.m_cancelAckReceived);
            expect(late.m_cancelAccepted);
            expect(late.m_cancelReason == "cancel_requested");
            expect(proc.lastId() == timedOutId + 1u);
            expect(proc.lateAbsorbedCount() == 1u);
            proc.terminate();
        }
        if (done) { SetEvent(done); hung.join(); CloseHandle(done); }
        UnregisterClassW(cls.c_str(), inst);
    };
    "真实grace用尽：cancel grace=10ms不足收终态→自动Job强杀真实helper；显式终态只记未交付"_test = [] {
        const auto cls = L"CLFCuaGraceProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::thread hung([&]() { HWND h = CreateWindowExW(0, cls.c_str(), L"grace target", WS_OVERLAPPEDWINDOW,
            60, 60, 260, 160, nullptr, nullptr, inst, nullptr); ready.set_value(h);
            WaitForSingleObject(done, INFINITE); if (h) DestroyWindow(h); });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            HANDLE watched = OpenProcess(SYNCHRONIZE, FALSE, proc.processId());
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err) && r.m_ok);
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(20);
            expect(!proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "x"}}, r, err));
            expect(err == "timeout");
            const auto targetId = proc.lastId();
            CLFCuaLateRecovery late;
            expect(!proc.cancelOrTerminateAfterTimeout(targetId, late, err, 10));
            expect(!late.m_targetTerminalReceived && late.m_cancelAckReceived);
            expect(late.m_cancelAccepted && late.m_cancelReason == "cancel_requested");
            expect(proc.lateAbsorbedCount() == 0u);
            expect(!proc.running());
            expect(proc.faulted() && !proc.ready());
            expect(watched != nullptr && WaitForSingleObject(watched, 3000) == WAIT_OBJECT_0);
            if (watched) CloseHandle(watched);
            expect(proc.generation() == 1u);
            {
                CLFCuaFrame rejected;
                expect(!proc.request(CLFCuaMethod::ListWindows, nlohmann::json::object(), rejected, err));
                expect(err == "faulted");
                std::string queuedErr;
                expect(!proc.sendQueuedRequest(CLFCuaMethod::ListWindows, nlohmann::json::object(), queuedErr));
                expect(queuedErr == "faulted");
            }
            // 不自动重启；显式重新 start 才是新 generation，重置进程层状态并能重新握手。
            expect(proc.start(helper, err));
            expect(proc.generation() == 2u && proc.running() && !proc.faulted());
            expect(proc.handshake(err) && proc.ready());
            expect(proc.shutdown(err));
        }
        if (done) { SetEvent(done); hung.join(); CloseHandle(done); }
        UnregisterClassW(cls.c_str(), inst);
    };
    "真实迟到成功：目标慢80ms但helper自然成功，父20ms已超时；recovery只记ok不交付，ack already_settled，后续请求正常"_test = [] {
        const auto cls = L"CLFCuaSlowSuccessProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = slowCharProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"slow success target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err) && r.m_ok);
            proc.setReadTimeoutMs(20);
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            expect(!proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "x"}}, r, err));
            expect(err == "timeout");
            const auto targetId = proc.lastId();
            CLFCuaLateRecovery late;
            expect(proc.cancelAfterTimeout(targetId, late, err, 2000));
            expect(late.m_targetTerminalReceived && late.m_targetOk && late.m_targetErrorCode.empty());
            expect(late.m_cancelAckReceived && late.m_cancelAccepted && late.m_cancelReason == "cancel_requested");
            expect(proc.lateAbsorbedCount() == 1u);
            // 不把 late.m_targetOk 当调用成功；迟到只记录。后续新普通请求仍正常。
            proc.setReadTimeoutMs(0);
            expect(proc.request(CLFCuaMethod::ListWindows, nlohmann::json::object(), r, err) && r.m_ok);
            expect(r.m_id == targetId + 2u);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
    };
    "start 不存在的 helper：明确失败、不递增 generation、不留下 running"_test = [] {
        CLFCuaWin32HelperProcess proc; std::string err;
        wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH, temp);
        expect(!proc.start(std::wstring(temp) + L"CLFCuaHelper-does-not-exist.exe", err));
        expect(!proc.running() && proc.generation() == 0u && !proc.ready());
        expect(err.find("CreateProcessW") == 0u);
    };
    "错误 helper（不实现协议）handshake失败→faulted；不把进程存活误当Ready"_test = [] {
        wchar_t sys[MAX_PATH]{}; GetSystemDirectoryW(sys, MAX_PATH);
        const std::wstring other = std::wstring(sys) + L"\\ping.exe";
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(proc.start(other, err));
        if (!proc.running()) return;
        // ping.exe 无参数很快打印用法并退出，不产生协议 hello；父握手必须有界失败。
        expect(!proc.handshake(err));
        expect(proc.faulted() && !proc.ready());
        proc.terminate();
    };
    "真实父Client→helper type_text→独立泵窗口 WM_CHAR：中文/ASCII逐码元实际到达"_test = [] {
        { std::lock_guard<std::mutex> lock(g_typedMutex); g_typed.clear(); g_typedRecords.clear(); }
        const auto cls = L"CLFCuaTypedProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = typingProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"typing target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            CLFCuaFrame r;
            // HT-10 基线：真实 helper 全部四类输入前后，前台窗口/真实指针/剪贴板序号不得改变
            // （只允许窗口定向同步消息，不得 SendInput/抢焦点/动真实指针/改剪贴板）。
            const HWND foregroundBefore = GetForegroundWindow();
            POINT cursorBefore{};
            expect(GetCursorPos(&cursorBefore) != 0);
            const DWORD clipboardBefore = GetClipboardSequenceNumber();
            LASTINPUTINFO lastInputBefore{};
            lastInputBefore.cbSize = sizeof(lastInputBefore);
            const DWORD lastInputTickBefore =
                GetLastInputInfo(&lastInputBefore) ? lastInputBefore.dwTime : 0;
            expect(proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "Hi你"}}, r, err));
            expect(r.m_ok && r.m_result["sent_utf16_units"].get<int>() == 3);
            { std::lock_guard<std::mutex> lock(g_typedMutex); expect(g_typed == L"Hi\u4F60"); }
            { std::lock_guard<std::mutex> lock(g_typedMutex); g_typed.clear(); }
            expect(proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "bad\ncontrol"}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_INPUT_UNSUPPORTED");
            { std::lock_guard<std::mutex> lock(g_typedMutex); expect(g_typed.empty()); }
            expect(proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", std::string("\xF0\x9F\x98\x80")}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_INPUT_UNSUPPORTED");
            { std::lock_guard<std::mutex> lock(g_typedMutex); expect(g_typed.empty()); }
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "left"}, {"count", 1}, {"x", 7}, {"y", 9}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 2);
            expect(proc.request(CLFCuaMethod::PressKey, nlohmann::json{{"window_id", id}, {"key", "Delete"}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 2);
            POINT rootScreen{7, 9};
            expect(ClientToScreen(target, &rootScreen) != 0);
            expect(proc.request(CLFCuaMethod::Scroll, nlohmann::json{{"window_id", id}, {"delta_x", 0}, {"delta_y", 2}, {"screen_x", static_cast<int>(rootScreen.x)}, {"screen_y", static_cast<int>(rootScreen.y)}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 1);
            {
                std::lock_guard<std::mutex> lock(g_typedMutex);
                expect(g_typedRecords.size() == 5u);
                if (g_typedRecords.size() == 5u) {
                    expect(g_typedRecords[0].msg == WM_LBUTTONDOWN && g_typedRecords[0].wp == MK_LBUTTON);
                    expect(g_typedRecords[0].lp == MAKELPARAM(7, 9));
                    expect(g_typedRecords[1].msg == WM_LBUTTONUP);
                    expect(g_typedRecords[2].msg == WM_KEYDOWN && g_typedRecords[2].wp == VK_DELETE);
                    expect(g_typedRecords[3].msg == WM_KEYUP && g_typedRecords[3].wp == VK_DELETE);
                    expect(g_typedRecords[4].msg == WM_MOUSEWHEEL && HIWORD(g_typedRecords[4].wp) == 240);
                }
            }
            { std::lock_guard<std::mutex> lock(g_typedMutex); g_typedRecords.clear(); }
            // HT-07 水平滚动：x正(看左)→WM_MOUSEHWHEEL zDelta=-120*x，lParam为屏幕坐标。
            POINT horizontalPoint{7, 9};
            expect(ClientToScreen(target, &horizontalPoint) != 0);
            expect(proc.request(CLFCuaMethod::Scroll,
                                nlohmann::json{{"window_id", id}, {"delta_x", 1}, {"delta_y", 0},
                                               {"screen_x", static_cast<int>(horizontalPoint.x)},
                                               {"screen_y", static_cast<int>(horizontalPoint.y)}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 1);
            {
                std::lock_guard<std::mutex> lock(g_typedMutex);
                expect(g_typedRecords.size() == 1u);
                if (g_typedRecords.size() == 1u) {
                    expect(g_typedRecords[0].msg == WM_MOUSEHWHEEL);
                    expect(static_cast<short>(HIWORD(g_typedRecords[0].wp)) == -120);
                    expect(g_typedRecords[0].lp == MAKELPARAM(horizontalPoint.x, horizontalPoint.y));
                }
            }
            { std::lock_guard<std::mutex> lock(g_typedMutex); g_typedRecords.clear(); }
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "left"}, {"count", 2}, {"x", 11}, {"y", 13}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 4);
            { std::lock_guard<std::mutex> lock(g_typedMutex);
                expect(g_typedRecords.size() == 4u);
                if (g_typedRecords.size() == 4u) {
                    expect(g_typedRecords[0].msg == WM_LBUTTONDOWN && g_typedRecords[0].wp == MK_LBUTTON);
                    expect(g_typedRecords[1].msg == WM_LBUTTONUP && g_typedRecords[1].wp == 0);
                    expect(g_typedRecords[2].msg == WM_LBUTTONDBLCLK && g_typedRecords[2].wp == MK_LBUTTON);
                    expect(g_typedRecords[3].msg == WM_LBUTTONUP && g_typedRecords[3].wp == 0);
                    for (const auto& rec : g_typedRecords) expect(rec.lp == MAKELPARAM(11, 13));
                }
            }
            { std::lock_guard<std::mutex> lock(g_typedMutex); g_typedRecords.clear(); }
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "right"}, {"count", 1}, {"x", 21}, {"y", 23}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 2);
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "middle"}, {"count", 1}, {"x", 31}, {"y", 33}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 2);
            { std::lock_guard<std::mutex> lock(g_typedMutex);
                expect(g_typedRecords.size() == 4u);
                if (g_typedRecords.size() == 4u) {
                    expect(g_typedRecords[0].msg == WM_RBUTTONDOWN && g_typedRecords[0].wp == MK_RBUTTON);
                    expect(g_typedRecords[1].msg == WM_RBUTTONUP && g_typedRecords[1].wp == 0);
                    expect(g_typedRecords[2].msg == WM_MBUTTONDOWN && g_typedRecords[2].wp == MK_MBUTTON);
                    expect(g_typedRecords[3].msg == WM_MBUTTONUP && g_typedRecords[3].wp == 0);
                    expect(g_typedRecords[0].lp == MAKELPARAM(21, 23) && g_typedRecords[1].lp == MAKELPARAM(21, 23));
                    expect(g_typedRecords[2].lp == MAKELPARAM(31, 33) && g_typedRecords[3].lp == MAKELPARAM(31, 33));
                }
            }
            // 全局前台/光标是会话级共享状态：其它并发窗口测试（已用 CTest
            // RESOURCE_LOCK串行化）或真实用户在测试期间操作，都可能合法改变它。
            // 只把「没有外部输入时间戳推进」时的变化归因于helper；此时必须不变。
            LASTINPUTINFO lastInputAfter{};
            lastInputAfter.cbSize = sizeof(lastInputAfter);
            const DWORD lastInputTickAfter =
                GetLastInputInfo(&lastInputAfter) ? lastInputAfter.dwTime : 0;
            const bool externalInputObserved =
                lastInputTickAfter != 0 && lastInputTickAfter != lastInputTickBefore;
            expect(GetForegroundWindow() == foregroundBefore || externalInputObserved);
            POINT cursorAfter{};
            expect(GetCursorPos(&cursorAfter) != 0);
            expect((cursorAfter.x == cursorBefore.x && cursorAfter.y == cursorBefore.y)
                   || externalInputObserved);
            expect(GetClipboardSequenceNumber() == clipboardBefore);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
    };
    "真实父helper click叶窗口：root坐标(35,27)命中(10,20)子窗并以叶坐标(25,7)投递记录"_test = [] {
        const std::wstring parentCls = L"CLFCuaLeafParentProbe_" + std::to_wstring(GetCurrentProcessId());
        const std::wstring childCls = L"CLFCuaLeafChildProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW pw{}; pw.lpfnWndProc = DefWindowProcW; pw.hInstance = inst; pw.lpszClassName = parentCls.c_str();
        RegisterClassW(&pw);
        WNDCLASSW cw{}; cw.lpfnWndProc = typingProc; cw.hInstance = inst; cw.lpszClassName = childCls.c_str();
        RegisterClassW(&cw);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND parent = CreateWindowExW(0, parentCls.c_str(), L"leaf parent", WS_OVERLAPPEDWINDOW,
                                          60, 60, 340, 220, nullptr, nullptr, inst, nullptr);
            HWND child = CreateWindowExW(0, childCls.c_str(), L"", WS_CHILD | WS_VISIBLE,
                                         10, 20, 120, 40, parent, nullptr, inst, nullptr);
            ShowWindow(parent, SW_SHOWNOACTIVATE); UpdateWindow(parent);
            ready.set_value(child ? child : nullptr);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND child = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(child != nullptr && proc.start(helper, err));
        if (child && proc.running()) {
            { std::lock_guard<std::mutex> lock(g_typedMutex); g_typedRecords.clear(); }
            expect(proc.handshake(err));
            HWND root = GetParent(child);
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(root)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "left"}, {"count", 1}, {"x", 35}, {"y", 27}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 2);
            { std::lock_guard<std::mutex> lock(g_typedMutex);
                expect(g_typedRecords.size() == 2u);
                if (g_typedRecords.size() == 2u) {
                    expect(g_typedRecords[0].msg == WM_LBUTTONDOWN && g_typedRecords[0].wp == MK_LBUTTON);
                    expect(g_typedRecords[0].lp == MAKELPARAM(25, 7));
                    expect(g_typedRecords[1].msg == WM_LBUTTONUP && g_typedRecords[1].lp == MAKELPARAM(25, 7));
                }
            }
            POINT screenPoint{35, 27};
            expect(ClientToScreen(GetParent(child), &screenPoint) != 0);
            { std::lock_guard<std::mutex> lock(g_typedMutex); g_typedRecords.clear(); }
            expect(proc.request(CLFCuaMethod::Scroll, nlohmann::json{{"window_id", id}, {"delta_x", 0}, {"delta_y", 2}, {"screen_x", static_cast<int>(screenPoint.x)}, {"screen_y", static_cast<int>(screenPoint.y)}}, r, err));
            expect(r.m_ok && r.m_result["processed"].get<int>() == 1);
            { std::lock_guard<std::mutex> lock(g_typedMutex);
                expect(g_typedRecords.size() == 1u);
                if (g_typedRecords.size() == 1u) {
                    expect(g_typedRecords[0].msg == WM_MOUSEWHEEL);
                    expect(static_cast<short>(HIWORD(g_typedRecords[0].wp)) == 240);
                    expect(g_typedRecords[0].lp == MAKELPARAM(screenPoint.x, screenPoint.y));
                }
            }
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join();
        UnregisterClassW(parentCls.c_str(), inst); UnregisterClassW(childCls.c_str(), inst);
    };
    "真实部分发送：type_text第二字符超时→CUA_TIMEOUT/dispatched:true/uncertain:true/sent_utf16_units=1"_test = [] {
        g_partialChars = 0;
        const auto cls = L"CLFCuaPartialTextProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialTypeProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "ab"}}, r, err));
            expect(!r.m_ok);
            expect(r.m_error.m_code == "CUA_TIMEOUT");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain);
            expect(r.m_error.m_message.empty());
            expect(r.m_error.m_sentUtf16Units.has_value() && *r.m_error.m_sentUtf16Units == 1);
            expect(g_partialChars.load() >= 1);
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
    };
    "真实部分click：DOWN正常返回、UP超时→CUA_TIMEOUT uncertain/dispatched true且无sent_utf16_units"_test = [] {
        g_partialUps = 0;
        const auto cls = L"CLFCuaPartialClickProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialClickProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial click target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "left"}, {"count", 1}, {"x", 7}, {"y", 9}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain);
            expect(r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_partialUps.load() == 2);   // 原始 UP 超时后 helper 在预算内又尝试一次释放 UP
    };
    "真实部分press_key：DOWN成功、UP超250ms→原错误CUA_TIMEOUT/uncertain且KeyUp重试实际到达2次"_test = [] {
        g_partialKeyUps = 0;
        const auto cls = L"CLFCuaPartialKeyProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialKeyProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial key target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::PressKey, nlohmann::json{{"window_id", id}, {"key", "Delete"}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_partialKeyUps.load() == 2);
    };
    "真实部分right click：DOWN成功、UP超250ms→原CUA_TIMEOUT/uncertain且右UP重试到达2次"_test = [] {
        g_partialRightUps = 0;
        const auto cls = L"CLFCuaPartialRightProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialRightProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial right target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "right"}, {"count", 1}, {"x", 7}, {"y", 9}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_partialRightUps.load() == 2);
    };
    "真实部分middle click：DOWN成功、UP超250ms→原CUA_TIMEOUT/uncertain且中UP重试到达2次"_test = [] {
        g_partialMiddleUps = 0;
        const auto cls = L"CLFCuaPartialMiddleProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialMiddleProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial middle target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "middle"}, {"count", 1}, {"x", 7}, {"y", 9}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_partialMiddleUps.load() == 2);
    };
    "真实双击第三事件超时：DOWN+UP已处理→CUA_TIMEOUT/uncertain，只重试最后UP释放不再发DBLCLK"_test = [] {
        g_partialDoubleUps = 0;
        const auto cls = L"CLFCuaPartialDoubleProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialDoubleProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial double target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "left"}, {"count", 2}, {"x", 7}, {"y", 9}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_partialDoubleUps.load() == 2);   // 原计划的首次UP + 失败释放重试的最终UP；不重发DBLCLK
    };
    "真实scroll单事件超时：CUA_TIMEOUT/dispatched false/uncertain true，不虚报已处理也不称确定未送达"_test = [] {
        g_partialWheels = 0;
        const auto cls = L"CLFCuaPartialWheelProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = partialScrollProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"partial wheel target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            POINT screenPoint{7, 9}; expect(ClientToScreen(target, &screenPoint) != 0);
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Scroll, nlohmann::json{{"window_id", id}, {"delta_x", 0}, {"delta_y", 1}, {"screen_x", static_cast<int>(screenPoint.x)}, {"screen_y", static_cast<int>(screenPoint.y)}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(!r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_partialWheels.load() == 1);
    };
    "真实press_key首事件DOWN超时：CUA_TIMEOUT/uncertain、无dispatched，后续UP未发送"_test = [] {
        g_slowKeyDowns = 0; g_slowKeyUps = 0;
        const auto cls = L"CLFCuaSlowKeyDownProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = slowKeyDownProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"slow keydown target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && proc.start(helper, err));
        if (target && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::PressKey, nlohmann::json{{"window_id", id}, {"key", "Delete"}}, r, err));
            expect(!r.m_ok && r.m_error.m_code == "CUA_TIMEOUT");
            expect(!r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join(); UnregisterClassW(cls.c_str(), inst);
        expect(g_slowKeyDowns.load() == 1 && g_slowKeyUps.load() == 0);
    };
    "真实在途取消的type_text：首字符处理后cancel accepted:true→CUA_CANCELLED/partial/sent_units=1，只到达A"_test = [] {
        g_cancelChars = 0;
        const auto cls = L"CLFCuaCancelableTypeProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = cancelableTypeProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HANDLE first = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_firstCancelChar = first;
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"cancelable type target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && first != nullptr && proc.start(helper, err));
        if (target && first && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r, ack;
            expect(proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "ABCDEFGHIJ"}}, r, err,
                [&](std::uint64_t) {
                    WaitForSingleObject(first, 2000);
                    // 慢速type_text仍在途时排队第二普通请求；本request读循环按id分派其BUSY响应。
                    std::string busyErr;
                    expect(proc.sendQueuedRequest(CLFCuaMethod::ListWindows, nlohmann::json::object(), busyErr));
                    expect(proc.sendQueuedRequest(CLFCuaMethod::ListWindows, nlohmann::json::object(), busyErr));
                }, &ack));
            expect(ack.m_ok && ack.m_result["accepted"].get<bool>() && ack.m_result["reason"] == "cancel_requested");
            expect(!r.m_ok && r.m_error.m_code == "CUA_CANCELLED");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            const int cancelledCount = g_cancelChars.load();
            expect(cancelledCount >= 1 && cancelledCount < 10);   // 已处理前缀，未发送完全部10字符
            expect(r.m_error.m_sentUtf16Units.has_value() && *r.m_error.m_sentUtf16Units == cancelledCount);
            CLFCuaFrame busy;
            expect(proc.takeQueuedResponse(busy));
            expect(!busy.m_ok && busy.m_error.m_code == "CUA_BUSY");
            CLFCuaFrame busy2;
            expect(proc.takeQueuedResponse(busy2));
            expect(!busy2.m_ok && busy2.m_error.m_code == "CUA_BUSY");
            expect(busy2.m_id == busy.m_id + 1u);
            CLFCuaFrame none;
            expect(!proc.takeQueuedResponse(none));   // 两条均已分派取完，不重复交付
            proc.setReadTimeoutMs(0);
            // 取消后的下一轮：worker已被join、旗标已清；同一helper/窗口可继续正常输入。
            expect(proc.request(CLFCuaMethod::TypeText, nlohmann::json{{"window_id", id}, {"text", "OK"}}, r, err));
            expect(r.m_ok && r.m_result["sent_utf16_units"].get<int>() == 2);
            expect(g_cancelChars.load() == cancelledCount + 2);
            expect(proc.shutdown(err));
        }
        g_firstCancelChar = nullptr;
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join();
        if (first) CloseHandle(first);
        UnregisterClassW(cls.c_str(), inst);
    };
    "真实在途取消双击：首DOWN后cancel accepted→CUA_CANCELLED/partial，仅重试UP释放不继续DBLCLK"_test = [] {
        g_cancelClickDowns = 0; g_cancelClickUps = 0; g_cancelClickDbls = 0;
        const auto cls = L"CLFCuaCancelableClickProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = cancelableClickProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HANDLE first = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_cancelClickEvent = first;
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"cancelable click target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && first != nullptr && proc.start(helper, err));
        if (target && first && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r, ack;
            expect(proc.request(CLFCuaMethod::Click, nlohmann::json{{"window_id", id}, {"button", "left"}, {"count", 2}, {"x", 7}, {"y", 9}}, r, err,
                [&](std::uint64_t) { WaitForSingleObject(first, 2000); }, &ack));
            expect(ack.m_ok && ack.m_result["accepted"].get<bool>() && ack.m_result["reason"] == "cancel_requested");
            expect(!r.m_ok && r.m_error.m_code == "CUA_CANCELLED");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            expect(g_cancelClickDowns.load() == 1 && g_cancelClickUps.load() == 1 && g_cancelClickDbls.load() == 0);
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        g_cancelClickEvent = nullptr;
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join();
        if (first) CloseHandle(first);
        UnregisterClassW(cls.c_str(), inst);
    };
    "真实在途取消press_key：DOWN后cancel accepted→CUA_CANCELLED/partial，KeyUp释放一次到达且无sent units"_test = [] {
        g_cancelKeyDowns = 0; g_cancelKeyUps = 0;
        const auto cls = L"CLFCuaCancelableKeyProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = cancelableKeyProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HANDLE first = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_cancelKeyEvent = first;
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"cancelable key target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && first != nullptr && proc.start(helper, err));
        if (target && first && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r, ack;
            expect(proc.request(CLFCuaMethod::PressKey, nlohmann::json{{"window_id", id}, {"key", "Delete"}}, r, err,
                [&](std::uint64_t) { WaitForSingleObject(first, 2000); }, &ack));
            expect(ack.m_ok && ack.m_result["accepted"].get<bool>() && ack.m_result["reason"] == "cancel_requested");
            expect(!r.m_ok && r.m_error.m_code == "CUA_CANCELLED");
            expect(r.m_error.m_dispatched && r.m_error.m_uncertain && r.m_error.m_message.empty());
            expect(!r.m_error.m_sentUtf16Units.has_value());
            expect(g_cancelKeyDowns.load() == 1 && g_cancelKeyUps.load() == 1);
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        g_cancelKeyEvent = nullptr;
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join();
        if (first) CloseHandle(first);
        UnregisterClassW(cls.c_str(), inst);
    };
    "真实scroll单事件在途cancel ack accepted但目标先正常完成→正常终态胜出不误报取消"_test = [] {
        g_cancelWheels = 0;
        const auto cls = L"CLFCuaCancelableWheelProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = cancelableScrollProc; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HANDLE first = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_cancelWheelEvent = first;
        std::promise<HWND> ready; std::atomic<DWORD> tid{0};
        std::thread pump([&]() { tid = GetCurrentThreadId();
            HWND h = CreateWindowExW(0, cls.c_str(), L"cancelable wheel target", WS_OVERLAPPEDWINDOW,
                                     60, 60, 260, 160, nullptr, nullptr, inst, nullptr);
            ShowWindow(h, SW_SHOWNOACTIVATE); UpdateWindow(h); ready.set_value(h);
            MSG msg{}; while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); } });
        HWND target = ready.get_future().get();
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(target != nullptr && first != nullptr && proc.start(helper, err));
        if (target && first && proc.running()) {
            expect(proc.handshake(err));
            wchar_t idbuf[32]{}; std::swprintf(idbuf, 32, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(target)));
            std::string id; for (wchar_t c : std::wstring(idbuf)) id.push_back(static_cast<char>(c));
            POINT screenPoint{7, 9}; expect(ClientToScreen(target, &screenPoint) != 0);
            proc.setReadTimeoutMs(3000);
            CLFCuaFrame r, ack;
            expect(proc.request(CLFCuaMethod::Scroll, nlohmann::json{{"window_id", id}, {"delta_x", 0}, {"delta_y", 1}, {"screen_x", static_cast<int>(screenPoint.x)}, {"screen_y", static_cast<int>(screenPoint.y)}}, r, err,
                [&](std::uint64_t) { WaitForSingleObject(first, 2000); }, &ack));
            expect(ack.m_ok && ack.m_result["accepted"].get<bool>() && ack.m_result["reason"] == "cancel_requested");
            // 单事件已成功处理后已没有下一检查点：正常终态先到，取消不把它改判失败。
            expect(r.m_ok && r.m_result["processed"].get<int>() == 1);
            expect(g_cancelWheels.load() == 1);
            proc.setReadTimeoutMs(0);
            expect(proc.shutdown(err));
        }
        g_cancelWheelEvent = nullptr;
        PostThreadMessageW(tid.load(), WM_QUIT, 0, 0); pump.join();
        if (first) CloseHandle(first);
        UnregisterClassW(cls.c_str(), inst);
    };
};
int main() {
#ifdef _WIN32
    // 夹具进程与 helper 同为 Per-Monitor DPI awareness v2，避免跨进程窗口坐标
    // 在非 96 DPI 下被一边虚拟化而另一边使用物理像素导致 lParam 期望漂移。
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    const auto setContext = user32 ? reinterpret_cast<SetProcessDpiAwarenessContextFn>(
                                         GetProcAddress(user32, "SetProcessDpiAwarenessContext"))
                                   : nullptr;
    if (setContext) (void)setContext(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4)));
#endif
}
