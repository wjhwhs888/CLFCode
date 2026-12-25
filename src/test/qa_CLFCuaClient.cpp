// qa_CLFCuaClient.cpp — CUA client：pending 纯状态机 + 独立读线程/条件队列
// + FakeClock/FakeHelperTransport 的 CL-01~09 确定性用例 + _WIN32 真实 helper 集成。

#include <boost/ut.hpp>

#include "CLFComputerUse/CLFCuaClient.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sstream>
#endif
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace boost::ut;
using namespace CLF::CLFCua;

namespace {

// FakeHelperTransport：与 CLFCuaClient 同一进程、同一 FakeClock 下脚本化驱动。
// 测试线程只用 cv 等待“请求已写出/状态已到”作防挂死护栏，不用墙钟制造超时。
struct SentRequest {
    CLFCuaMethod m_method = CLFCuaMethod::Hello;
    std::uint64_t m_id = 0;
    nlohmann::json m_params;
};

struct InboundEvent {
    CLFCuaReadStatus m_status = CLFCuaReadStatus::Frame;
    CLFCuaFrame m_frame;
    std::string m_error;
};

struct FakeState {
    mutable std::mutex m_mu;
    std::condition_variable m_cv;
    std::deque<InboundEvent> m_inbound;
    std::vector<SentRequest> m_sent;
    bool m_terminated = false;
    bool m_exitReady = false;
    std::uint32_t m_exitCode = 0;
    int m_terminateCount = 0;
    int m_startCount = 0;
    bool m_failStart = false;
    std::string m_failError;
    std::uint32_t m_pid = 4242;

    int terminateCount() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_terminateCount;
    }
    int startCount() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_startCount;
    }
    void setStartFailure(const std::string& message) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_failStart = true;
        m_failError = message;
    }
    bool waitForSent(std::size_t count, unsigned guardMs = 5000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(guardMs),
                             [&] { return m_sent.size() >= count; });
    }
    bool waitForTerminated(unsigned guardMs = 5000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(guardMs), [&] { return m_terminated; });
    }
    std::vector<SentRequest> sent() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_sent;
    }
    std::size_t sentCount() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_sent.size();
    }
    SentRequest sentAt(std::size_t index) const {
        std::lock_guard<std::mutex> lk(m_mu);
        return index < m_sent.size() ? m_sent[index] : SentRequest{};
    }
    void pushEvent(InboundEvent event) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_inbound.push_back(std::move(event));
        m_cv.notify_all();
    }
    void pushOk(std::uint64_t id, const nlohmann::json& result = nlohmann::json::object()) {
        InboundEvent event;
        event.m_status = CLFCuaReadStatus::Frame;
        event.m_frame.m_isResponse = true;
        event.m_frame.m_id = id;
        event.m_frame.m_ok = true;
        event.m_frame.m_result = result.is_object() ? result : nlohmann::json::object();
        pushEvent(std::move(event));
    }
    void pushError(std::uint64_t id, const std::string& code, bool dispatched, bool uncertain,
                   std::optional<int> sentUnits = std::nullopt, const std::string& message = "") {
        InboundEvent event;
        event.m_status = CLFCuaReadStatus::Frame;
        event.m_frame.m_isResponse = true;
        event.m_frame.m_id = id;
        event.m_frame.m_ok = false;
        event.m_frame.m_error.m_code = code;
        event.m_frame.m_error.m_message = message;
        event.m_frame.m_error.m_dispatched = dispatched;
        event.m_frame.m_error.m_uncertain = uncertain;
        event.m_frame.m_error.m_sentUtf16Units = sentUnits;
        pushEvent(std::move(event));
    }
    void pushStatus(CLFCuaReadStatus status, const std::string& error = "") {
        InboundEvent event;
        event.m_status = status;
        event.m_error = error;
        pushEvent(std::move(event));
    }
    void pushFrame(const CLFCuaFrame& frame) {
        InboundEvent event;
        event.m_status = CLFCuaReadStatus::Frame;
        event.m_frame = frame;
        pushEvent(std::move(event));
    }
    void resetForNextSession() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_inbound.clear();
        m_sent.clear();
        m_terminated = false;
        m_exitReady = false;
        m_exitCode = 0;
        m_terminateCount = 0;
        m_failStart = false;
        m_failError.clear();
    }
};

struct FakeTransport final : ICLFCuaTransport {
    explicit FakeTransport(std::shared_ptr<FakeState> state) : m_state(std::move(state)) {}

    CLFCuaReadStatus readFrame(CLFCuaFrame& frame, std::string& error) override {
        std::unique_lock<std::mutex> lk(m_state->m_mu);
        m_state->m_cv.wait(lk, [&] { return m_state->m_terminated || !m_state->m_inbound.empty(); });
        if (m_state->m_terminated) {
            error = "fake helper terminated";
            return CLFCuaReadStatus::Eof;
        }
        InboundEvent event = std::move(m_state->m_inbound.front());
        m_state->m_inbound.pop_front();
        if (event.m_status == CLFCuaReadStatus::Frame) frame = event.m_frame;
        error = event.m_error;
        return event.m_status;
    }
    bool writeFrame(const std::vector<std::uint8_t>& bytes, std::string& error) override {
        std::lock_guard<std::mutex> lk(m_state->m_mu);
        if (m_state->m_terminated) {
            error = "fake helper terminated";
            return false;
        }
        const auto decoded = decodeFrame(std::string_view(
            reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (decoded.m_status != CLFDecodeStatus::Ok ||
            decoded.m_consumed != bytes.size() || decoded.m_frame.m_isResponse) {
            error = "fake helper got invalid request frame";
            return false;
        }
        m_state->m_sent.push_back(SentRequest{decoded.m_frame.m_method, decoded.m_frame.m_id,
                                              decoded.m_frame.m_params});
        m_state->m_cv.notify_all();
        return true;
    }
    bool waitForExit(unsigned) override {
        std::lock_guard<std::mutex> lk(m_state->m_mu);
        return m_state->m_exitReady || m_state->m_terminated;
    }
    bool exitCode(std::uint32_t& code) override {
        std::lock_guard<std::mutex> lk(m_state->m_mu);
        code = m_state->m_exitCode;
        return true;
    }
    void terminate() override {
        std::lock_guard<std::mutex> lk(m_state->m_mu);
        if (!m_state->m_terminated) {
            m_state->m_terminated = true;
            ++m_state->m_terminateCount;
        }
        m_state->m_cv.notify_all();
    }
    std::uint32_t processId() const override {
        std::lock_guard<std::mutex> lk(m_state->m_mu);
        return m_state->m_pid;
    }

private:
    std::shared_ptr<FakeState> m_state;
};

struct FakeFactory final : ICLFCuaProcessFactory {
    explicit FakeFactory(std::shared_ptr<FakeState> state) : m_state(std::move(state)) {}
    std::unique_ptr<ICLFCuaTransport> start(std::string& error) override {
        std::lock_guard<std::mutex> lk(m_state->m_mu);
        ++m_state->m_startCount;
        if (m_state->m_failStart) {
            error = m_state->m_failError;
            return nullptr;
        }
        return std::make_unique<FakeTransport>(m_state);
    }
    std::shared_ptr<FakeState> m_state;
};

struct FakeClient {
    std::shared_ptr<FakeState> state = std::make_shared<FakeState>();
    std::shared_ptr<CLFCuaFakeClock> clock = std::make_shared<CLFCuaFakeClock>();
    CLFCuaClient client;

    FakeClient() : client(std::make_unique<FakeFactory>(state), clock) {}
    FakeClient(const FakeClient&) = delete;
    FakeClient& operator=(const FakeClient&) = delete;
};

nlohmann::json helloResult(bool locked = false) {
    nlohmann::json result;
    result["protocolVersion"] = kProtocolVersion;
    result["helperVersion"] = "fake-helper-1.0";
    result["platform"] = "windows";
    result["input_routes"] = nlohmann::json::array({"window_messages"});
    result["methods"] = nlohmann::json::array({"hello", "list_windows", "screenshot", "click",
                                               "scroll", "type_text", "press_key", "shutdown",
                                               "cancel"});
    result["coordinate_space"] = "screenshot_pixels";
    result["session_locked"] = locked;
    return result;
}

bool startFake(FakeClient& fake, bool locked = false, std::string* errorOut = nullptr) {
    bool started = false;
    std::string error;
    std::thread starter([&] { started = fake.client.start(error); });
    const bool sawSent = fake.state->waitForSent(1, 3000);
    if (!sawSent) {
        // 防挂死：让线程结束，返回失败；随后 join 必须先解除阻塞。
        fake.state->pushStatus(CLFCuaReadStatus::Eof, "test guard");
        starter.join();
        if (errorOut) *errorOut = "guard: hello request not written";
        return false;
    }
    const SentRequest hello = fake.state->sentAt(0);
    expect(hello.m_method == CLFCuaMethod::Hello);
    expect(hello.m_id == 1u);
    fake.state->pushOk(hello.m_id, helloResult(locked));
    starter.join();
    if (errorOut) *errorOut = error;
    return started;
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

#ifdef _WIN32
// 真实 helper 集成夹具：独立线程创建并持续泵消息的可见顶层窗口。
// WM_CHAR 每次 Sleep(100ms)（< 单事件 250ms 上限），首字符 SetEvent 便于确定性注入取消/强杀。
HANDLE g_realSlowCharEvent = nullptr;
std::atomic<int> g_realSlowCharCount{0};
std::atomic<int> g_realMouseDownCount{0};
std::atomic<int> g_realKeyDownCount{0};
std::atomic<int> g_realWheelCount{0};
std::atomic<int> g_realWindowSerial{0};

LRESULT CALLBACK realSlowCharProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CHAR) {
        const int n = ++g_realSlowCharCount;
        if (n == 1 && g_realSlowCharEvent) SetEvent(g_realSlowCharEvent);
        Sleep(100);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) {
        ++g_realMouseDownCount;
        return 0;
    }
    if (msg == WM_KEYDOWN) {
        ++g_realKeyDownCount;
        return 0;
    }
    if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
        ++g_realWheelCount;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

std::string hwndIdString(HWND hwnd) {
    std::ostringstream out;
    out << "0x" << std::uppercase << std::hex << reinterpret_cast<std::uintptr_t>(hwnd);
    return out.str();
}

// CL-10：读取真实 helper 进程的 PEB 命令行（ProcessCommandLineInformation=60）。
bool queryProcessCommandLine(DWORD pid, std::wstring& out) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    struct UnicodeStringHeader {
        USHORT Length;
        USHORT MaximumLength;
        wchar_t* Buffer;
    };
    using QueryProcessInformation = LONG(NTAPI*)(HANDLE, ULONG, void*, ULONG, ULONG*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto query = ntdll ? reinterpret_cast<QueryProcessInformation>(
                                   GetProcAddress(ntdll, "NtQueryInformationProcess"))
                             : nullptr;
    bool ok = false;
    if (query) {
        std::vector<unsigned char> buffer(4096);
        ULONG returned = 0;
        const LONG status = query(process, 60, buffer.data(),
                                  static_cast<ULONG>(buffer.size()), &returned);
        if (status >= 0) {
            const auto* text = reinterpret_cast<const UnicodeStringHeader*>(buffer.data());
            if (text->Buffer && text->Length > 0 && (text->Length % 2) == 0) {
                out.assign(text->Buffer, text->Length / 2);
                ok = true;
            }
        }
    }
    CloseHandle(process);
    return ok;
}

// kernelbase!CompareObjectHandles 动态取址（Win10+）；返回 -1=不可用，0=不同对象，1=同一对象。
int compareObjectHandles(HANDLE a, HANDLE b) {
    using CompareFn = BOOL(WINAPI*)(HANDLE, HANDLE);
    static const CompareFn fn = [] {
        HMODULE module = GetModuleHandleW(L"kernelbase.dll");
        if (!module) module = GetModuleHandleW(L"kernel32.dll");
        return module ? reinterpret_cast<CompareFn>(GetProcAddress(module, "CompareObjectHandles")) : nullptr;
    }();
    if (!fn) return -1;
    return fn(a, b) ? 1 : 0;
}

#if defined(_WIN64)
struct SystemHandleEntry {
    void* Object;
    std::uintptr_t UniqueProcessId;
    std::uintptr_t HandleValue;
    std::uint32_t GrantedAccess;
    std::uint16_t CreatorBackTraceIndex;
    std::uint16_t ObjectTypeIndex;
    std::uint32_t HandleAttributes;
    std::uint32_t Reserved;
};
static_assert(sizeof(SystemHandleEntry) == 40, "x64 SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX layout");
struct SystemHandleHeader {
    std::uintptr_t NumberOfHandles;
    std::uintptr_t Reserved;
};

// 仅取句柄数值（Object 指针在无权 SeDebugPrivilege 时可能被清零，不能用于比较）。
bool collectProcessHandleValues(DWORD pid, std::vector<std::uintptr_t>& values) {
    using QuerySystemInformation = LONG(NTAPI*)(ULONG, void*, ULONG, ULONG*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto query = ntdll ? reinterpret_cast<QuerySystemInformation>(
                                   GetProcAddress(ntdll, "NtQuerySystemInformation"))
                             : nullptr;
    if (!query) return false;
    constexpr LONG kInfoLengthMismatch = static_cast<LONG>(0xC0000004u);
    std::size_t size = 1u << 20;
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::vector<unsigned char> buffer(size);
        ULONG returned = 0;
        const LONG status = query(64, buffer.data(), static_cast<ULONG>(buffer.size()), &returned);
        if (status == kInfoLengthMismatch) {
            size = returned > buffer.size() ? static_cast<std::size_t>(returned) + 65536u : size * 2u;
            continue;
        }
        if (status < 0) return false;
        const auto* header = reinterpret_cast<const SystemHandleHeader*>(buffer.data());
        const std::size_t count = static_cast<std::size_t>(header->NumberOfHandles);
        if (count > (buffer.size() - sizeof(SystemHandleHeader)) / sizeof(SystemHandleEntry)) return false;
        const auto* entries = reinterpret_cast<const SystemHandleEntry*>(buffer.data() + sizeof(SystemHandleHeader));
        values.clear();
        for (std::size_t i = 0; i < count; ++i) {
            if (entries[i].UniqueProcessId == static_cast<std::uintptr_t>(pid))
                values.push_back(entries[i].HandleValue);
        }
        return true;
    }
    return false;
}
#endif

// user32!GetDpiAwarenessContextForProcess + AreDpiAwarenessContextsEqual
// 返回 1=Per-Monitor V2，0=其他 awareness，-1=API 不可用/查询失败。
int queryProcessDpiAwarenessV2(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return -1;
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    using GetContextFn = HANDLE(WINAPI*)(HANDLE);
    using EqualFn = BOOL(WINAPI*)(HANDLE, HANDLE);
    const auto getContext = user32 ? reinterpret_cast<GetContextFn>(
                                         GetProcAddress(user32, "GetDpiAwarenessContextForProcess"))
                                   : nullptr;
    const auto equal = user32 ? reinterpret_cast<EqualFn>(
                                    GetProcAddress(user32, "AreDpiAwarenessContextsEqual"))
                              : nullptr;
    int result = -1;
    if (getContext && equal) {
        HANDLE context = getContext(process);
        if (context) {
            const HANDLE perMonitorV2 = reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4));
            result = equal(context, perMonitorV2) ? 1 : 0;
        }
    }
    CloseHandle(process);
    return result;
}

struct RealPumpWindow {
    HINSTANCE m_instance = nullptr;
    std::wstring m_class;
    std::thread m_thread;
    HWND m_hwnd = nullptr;
    std::atomic<DWORD> m_threadId{0};

    RealPumpWindow(std::wstring className, WNDPROC proc)
        : m_instance(GetModuleHandleW(nullptr)), m_class(std::move(className)) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = m_instance;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = m_class.c_str();
        RegisterClassW(&wc);
        std::promise<HWND> ready;
        m_thread = std::thread([this, &ready] {
            m_threadId = GetCurrentThreadId();
            // 不加 WS_VISIBLE 在 CreateWindowExW 上直接显示（避免激活/抢前台影响并行
            // 的 foreground 断言）；创建后仍用 SW_SHOWNOACTIVATE 成为可见窗口。
            HWND h = CreateWindowExW(WS_EX_NOACTIVATE, m_class.c_str(), L"CLFCuaClient real target",
                                     WS_OVERLAPPEDWINDOW, 80, 80, 320, 200,
                                     nullptr, nullptr, m_instance, nullptr);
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
    ~RealPumpWindow() {
        if (m_thread.joinable()) {
            const DWORD tid = m_threadId.load();
            if (tid != 0) PostThreadMessageW(tid, WM_QUIT, 0, 0);
            m_thread.join();
        }
        if (!m_class.empty()) UnregisterClassW(m_class.c_str(), m_instance);
    }
    RealPumpWindow(const RealPumpWindow&) = delete;
    RealPumpWindow& operator=(const RealPumpWindow&) = delete;
    static std::wstring uniqueClass(const wchar_t* label) {
        return std::wstring(L"CLFCuaClientReal_") + label + L"_" +
               std::to_wstring(GetCurrentProcessId()) + L"_" +
               std::to_wstring(++g_realWindowSerial);
    }
};
#endif

} // namespace

suite qa_CLFCuaClient = [] {
    "pending：allocateId 单调唯一；普通请求首个终态 Delivered，重复终态协议错，未知 id 错"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        const auto b = t.allocateId();
        expect(a == 1u && b == 2u && a != b);
        expect(t.openOrdinary(a));
        expect(!t.openOrdinary(a));             // id 复用拒绝
        expect(t.activeOrdinaryCount() == 1u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::Delivered);
        expect(t.isActive(a) == false);
        expect(t.activeOrdinaryCount() == 0u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::DuplicateActiveTerminal);
        expect(t.terminalResponse(99999) == CLFCuaDelivery::UnknownId);
    };

    "pending：超时 tombstone 后迟到终态只吸收计数，不再 Delivered；幂等/未知超时拒绝"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        expect(t.openOrdinary(a));
        expect(t.markTimedOut(a));
        expect(t.isTombstone(a));
        expect(t.isActive(a) == false);
        expect(t.activeOrdinaryCount() == 0u);
        expect(!t.markTimedOut(a));             // 已 tombstone 不可再超时
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 1u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 2u);
        expect(!t.markTimedOut(777));
        expect(t.terminalResponse(777) == CLFCuaDelivery::UnknownId);
    };

    "cancel：独立 id B/target A；ack 只结算 B，A 仍活动且其终态独立；目标非法拒绝"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        expect(t.openOrdinary(a));
        const auto b = t.allocateId();
        expect(t.openCancel(b, a));
        expect(t.activeOrdinaryCount() == 1u);
        expect(t.activeCancelCount() == 1u);
        expect(t.terminalResponse(b) == CLFCuaDelivery::CancelAck);
        expect(t.activeCancelCount() == 0u);
        expect(t.isActive(a));                   // cancel ack 不代替 A 终态
        expect(t.terminalResponse(a) == CLFCuaDelivery::Delivered);
        expect(t.terminalResponse(b) == CLFCuaDelivery::DuplicateActiveTerminal);
        // 目标不存在/已结算/是 cancel 自身均不能发起 cancel。
        const auto c = t.allocateId();
        expect(!t.openCancel(c, a));
        expect(!t.openCancel(c, 55555));
        const auto d = t.allocateId();
        expect(t.openCancel(d, b) == false);
        // cancel 自身超时也进 tombstone，迟到 ack 仅吸收。
        const auto e = t.allocateId();
        expect(t.openOrdinary(e));
        const auto f = t.allocateId();
        expect(t.openCancel(f, e));
        expect(t.markTimedOut(f));
        expect(t.terminalResponse(f) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.isActive(e));
    };
    "超时 tombstone 目标仍允许 openCancel；迟到终态只吸收，cancel ack 不交付到目标槽"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        expect(t.openOrdinary(a));
        expect(t.markTimedOut(a));
        const auto b = t.allocateId();
        expect(t.openCancel(b, a));              // 父已本地超时，仍需 cancel 回收
        expect(t.activeCancelCount() == 1u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 1u);
        expect(t.terminalResponse(b) == CLFCuaDelivery::CancelAck);
        expect(t.activeCancelCount() == 0u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 2u);
    };

    "CL-01：Fake hello→Ready；顺序普通请求配对/截图元数据/错误响应；优雅关闭"_test = [] {
        FakeClient fake;
        bool started = false;
        std::string err;
        std::thread starter([&] { started = fake.client.start(err); });
        expect(fake.state->waitForSent(1));
        const SentRequest hello = fake.state->sentAt(0);
        expect(hello.m_method == CLFCuaMethod::Hello);
        expect(hello.m_id == 1u);
        expect(hello.m_params.is_object() && hello.m_params.empty());
        fake.state->pushOk(hello.m_id, helloResult(true));
        starter.join();
        expect(started);
        expect(err.empty());
        expect(fake.client.ready());
        expect(!fake.client.faulted());
        expect(fake.client.state() == CLFCuaClientState::Ready);
        expect(fake.client.helperVersion() == "fake-helper-1.0");
        expect(fake.client.sessionLocked());
        expect(fake.client.generation() == 1u);
        expect(fake.client.processId() == 4242u);

        auto f1 = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
        });
        expect(fake.state->waitForSent(2));
        const SentRequest list = fake.state->sentAt(1);
        expect(list.m_method == CLFCuaMethod::ListWindows);
        expect(list.m_id == 2u);
        fake.state->pushOk(list.m_id, nlohmann::json{{"windows", nlohmann::json::array()}});
        const CLFCuaCallResult listResult = f1.get();
        expect(listResult.m_ok);
        expect(listResult.m_fromHelper);
        expect(listResult.m_id == 2u);
        expect(!listResult.m_dispatched.has_value());
        expect(!listResult.m_uncertain);
        expect(listResult.m_frame.m_result["windows"].is_array());

        auto f2 = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::Screenshot,
                                       nlohmann::json{{"window_id", "0x1"}});
        });
        expect(fake.state->waitForSent(3));
        const SentRequest shot = fake.state->sentAt(2);
        expect(shot.m_method == CLFCuaMethod::Screenshot);
        expect(shot.m_id == 3u);
        expect(shot.m_params["window_id"] == "0x1");
        const nlohmann::json shotResult{{"path", "C:/tmp/fake-shot.png"},
                                        {"mime", "image/png"}, {"size", 123},
                                        {"width", 800}, {"height", 600}};
        fake.state->pushOk(shot.m_id, shotResult);
        const CLFCuaCallResult shotCall = f2.get();
        expect(shotCall.m_ok && shotCall.m_fromHelper);
        expect(shotCall.m_frame.m_result == shotResult);

        auto f3 = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::TypeText,
                                       nlohmann::json{{"window_id", "0x1"}, {"text", "secret"}});
        });
        expect(fake.state->waitForSent(4));
        const SentRequest type = fake.state->sentAt(3);
        expect(type.m_method == CLFCuaMethod::TypeText);
        expect(type.m_id == 4u);
        expect(type.m_params["text"] == "secret");
        fake.state->pushError(type.m_id, "CUA_WINDOW_INVALID", true, true, 1, "target changed");
        const CLFCuaCallResult typeResult = f3.get();
        expect(!typeResult.m_ok);
        expect(typeResult.m_fromHelper);
        expect(typeResult.m_code == "CUA_WINDOW_INVALID");
        expect(typeResult.m_message == "target changed");
        expect(typeResult.m_dispatched.has_value() && *typeResult.m_dispatched);
        expect(typeResult.m_uncertain);
        expect(typeResult.m_sentUtf16Units.has_value() && *typeResult.m_sentUtf16Units == 1);
        expect(!typeResult.m_timedOut);

        bool shut = false;
        std::string shutErr;
        std::thread stopper([&] { shut = fake.client.shutdown(shutErr); });
        expect(fake.state->waitForSent(5));
        const SentRequest shutdown = fake.state->sentAt(4);
        expect(shutdown.m_method == CLFCuaMethod::Shutdown);
        expect(shutdown.m_id == 5u);
        expect(shutdown.m_params.is_object() && shutdown.m_params.empty());
        fake.state->pushOk(shutdown.m_id, nlohmann::json{{"status", "bye"}});
        fake.state->pushStatus(CLFCuaReadStatus::Eof);
        stopper.join();
        expect(shut);
        expect(shutErr.empty());
        expect(fake.client.state() == CLFCuaClientState::Stopped);
        expect(!fake.client.ready());
        expect(fake.client.generation() == 1u);
    };

    "CL-02：启动失败/hello 谎报/hello 错误/hello 3000ms 超时→Faulted，不自动重启"_test = [] {
        {
            FakeClient fake;
            fake.state->setStartFailure("helper executable not found: C:/fake/CLFCuaHelper.exe");
            std::string err;
            expect(!fake.client.start(err));
            expect(err.find("helper executable not found") != std::string::npos);
            expect(fake.client.faulted());
            expect(!fake.client.ready());
            expect(fake.client.state() == CLFCuaClientState::Faulted);
            expect(fake.client.generation() == 0u);
            std::string again;
            expect(!fake.client.start(again));
            expect(fake.state->startCount() == 1);
        }
        {
            FakeClient fake;
            bool started = true;
            std::string err;
            std::thread starter([&] { started = fake.client.start(err); });
            expect(fake.state->waitForSent(1));
            const std::uint64_t id = fake.state->sentAt(0).m_id;
            nlohmann::json bad = helloResult();
            bad["platform"] = "linux";
            fake.state->pushOk(id, bad);
            starter.join();
            expect(!started);
            expect(fake.client.faulted());
            expect(!fake.client.ready());
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
            expect(fake.client.generation() == 1u);
            expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
            std::string again;
            expect(!fake.client.start(again));
            expect(fake.state->startCount() == 1); // 不自动重启，也不因 start 再 spawn
        }
        {
            FakeClient fake;
            bool started = true;
            std::string err;
            std::thread starter([&] { started = fake.client.start(err); });
            expect(fake.state->waitForSent(1));
            fake.state->pushError(fake.state->sentAt(0).m_id, "CUA_UNSUPPORTED", false, false);
            starter.join();
            expect(!started);
            expect(fake.client.faulted());
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
            expect(err.find("hello error") != std::string::npos);
        }
        {
            FakeClient fake;
            std::atomic<bool> done{false};
            bool started = true;
            std::string err;
            std::thread starter([&] { started = fake.client.start(err); done = true; });
            expect(fake.state->waitForSent(1));
            fake.clock->advance(kHelloTimeoutMs - 1);
            expect(!done.load());
            expect(!fake.client.faulted());
            expect(!fake.client.ready());
            expect(fake.state->terminateCount() == 0);
            fake.clock->advance(1); // 恰点 3000ms
            starter.join();
            expect(done.load());
            expect(!started);
            expect(fake.client.faulted());
            expect(fake.client.faultCode() == "CUA_TIMEOUT");
            expect(err == "hello timeout");
            expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
            expect(fake.client.generation() == 1u);
        }
    };

    "CL-03：A 在途第二普通请求 CUA_BUSY 且不写帧；cancel B 独立 ack；A 结算后 C 才可发"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        auto af = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::TypeText,
                                       nlohmann::json{{"window_id", "0x1"}, {"text", "ABC"}});
        });
        expect(fake.state->waitForSent(2));
        const SentRequest a = fake.state->sentAt(1);
        expect(a.m_method == CLFCuaMethod::TypeText);
        const std::uint64_t idA = a.m_id;
        expect(idA == 2u);

        const CLFCuaCallResult busy = fake.client.execute(CLFCuaMethod::ListWindows,
                                                           nlohmann::json::object());
        expect(!busy.m_ok);
        expect(!busy.m_fromHelper);
        expect(busy.m_code == "CUA_BUSY");
        expect(!busy.m_uncertain);
        expect(!busy.m_faulted);
        expect(fake.state->sentCount() == 2u);
        expect(fake.client.ready());
        expect(af.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);

        auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
        expect(fake.state->waitForSent(3));
        const SentRequest cancel = fake.state->sentAt(2);
        expect(cancel.m_method == CLFCuaMethod::Cancel);
        expect(cancel.m_id > idA);
        expect(cancel.m_params.size() == 1u && cancel.m_params["target_id"] == idA);
        expect(fake.state->sentAt(0).m_method == CLFCuaMethod::Hello);
        expect(fake.state->sentAt(1).m_method == CLFCuaMethod::TypeText);
        fake.state->pushOk(cancel.m_id,
                           nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}});
        const CLFCuaCancelResult ack = cf.get();
        expect(ack.m_received && ack.m_ok && ack.m_accepted);
        expect(ack.m_reason == "cancel_requested");
        expect(ack.m_id == cancel.m_id);
        expect(ack.m_targetId == idA);
        expect(!ack.m_faulted);
        // ack 不代替 A 终态：A 仍未完成，必须等待它自己的 id 的响应。
        expect(af.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);

        fake.state->pushError(idA, "CUA_CANCELLED", true, true, 1, "");
        const CLFCuaCallResult aResult = af.get();
        expect(!aResult.m_ok && aResult.m_fromHelper);
        expect(aResult.m_code == "CUA_CANCELLED");
        expect(aResult.m_dispatched.has_value() && *aResult.m_dispatched);
        expect(aResult.m_uncertain);
        expect(aResult.m_sentUtf16Units.has_value() && *aResult.m_sentUtf16Units == 1);
        expect(!aResult.m_timedOut);
        expect(fake.client.activeOrdinaryId() == 0u);

        auto cFuture = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
        });
        expect(fake.state->waitForSent(4));
        const SentRequest c = fake.state->sentAt(3);
        expect(c.m_method == CLFCuaMethod::ListWindows);
        expect(c.m_id > cancel.m_id);
        fake.state->pushOk(c.m_id, nlohmann::json{{"windows", nlohmann::json::array()}});
        const CLFCuaCallResult cResult = cFuture.get();
        expect(cResult.m_ok && cResult.m_fromHelper);
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.state->sentCount() == 4u);
    };

    "CL-04：cancel 生效 partial/cancelled 仅一次 A 终态；B ack 先/后到都不代替 A"_test = [] {
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::Click,
                                           nlohmann::json{{"window_id", "0x1"}, {"x", 10}, {"y", 20}});
            });
            expect(fake.state->waitForSent(2));
            const std::uint64_t idA = fake.state->sentAt(1).m_id;
            auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
            expect(fake.state->waitForSent(3));
            const std::uint64_t idB = fake.state->sentAt(2).m_id;
            expect(fake.state->sentAt(2).m_method == CLFCuaMethod::Cancel);
            expect(fake.state->sentAt(2).m_params["target_id"] == idA);

            // A 终态先到、cancel ack 后到：partial flags 来自 A 自己。
            fake.state->pushError(idA, "CUA_CANCELLED", true, true);
            const CLFCuaCallResult ar = af.get();
            expect(!ar.m_ok && ar.m_fromHelper && ar.m_code == "CUA_CANCELLED");
            expect(ar.m_dispatched.has_value() && *ar.m_dispatched);
            expect(ar.m_uncertain);
            expect(!ar.m_sentUtf16Units.has_value());
            expect(cf.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);

            fake.state->pushOk(idB, nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}});
            const CLFCuaCancelResult cr = cf.get();
            expect(cr.m_received && cr.m_ok && cr.m_accepted);
            expect(cr.m_id == idB && cr.m_targetId == idA);
            expect(cr.m_reason == "cancel_requested");
            expect(fake.client.ready() && !fake.client.faulted());
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::Scroll,
                                           nlohmann::json{{"window_id", "0x1"}, {"x", 1}, {"y", 2},
                                                          {"delta_x", 0}, {"delta_y", 1}});
            });
            expect(fake.state->waitForSent(2));
            const std::uint64_t idA = fake.state->sentAt(1).m_id;
            auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
            expect(fake.state->waitForSent(3));
            const std::uint64_t idB = fake.state->sentAt(2).m_id;
            fake.state->pushOk(idB, nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}});
            const CLFCuaCancelResult cr = cf.get();
            expect(cr.m_received && cr.m_ok && cr.m_accepted);
            fake.state->pushError(idA, "CUA_CANCELLED", false, false);
            const CLFCuaCallResult ar = af.get();
            expect(!ar.m_ok && ar.m_fromHelper && ar.m_code == "CUA_CANCELLED");
            expect(ar.m_dispatched.has_value() && !*ar.m_dispatched);
            expect(!ar.m_uncertain);
            expect(!ar.m_sentUtf16Units.has_value());
            expect(!ar.m_timedOut);
        }
    };

    "CL-05：先到终态为准；A 正常完成后 cancel ack already_settled 或 accepted 均不误判"_test = [] {
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::Click,
                                           nlohmann::json{{"window_id", "0x1"}, {"x", 3}, {"y", 4}});
            });
            expect(fake.state->waitForSent(2));
            const std::uint64_t idA = fake.state->sentAt(1).m_id;
            auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
            expect(fake.state->waitForSent(3));
            const std::uint64_t idB = fake.state->sentAt(2).m_id;

            fake.state->pushOk(idA, nlohmann::json{{"processed", 2}});
            const CLFCuaCallResult ar = af.get();
            expect(ar.m_ok && ar.m_fromHelper);
            expect(ar.m_frame.m_result["processed"] == 2);
            expect(cf.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
            fake.state->pushOk(idB, nlohmann::json{{"accepted", false}, {"reason", "already_settled"}});
            const CLFCuaCancelResult cr = cf.get();
            expect(cr.m_received && cr.m_ok);
            expect(!cr.m_accepted);
            expect(cr.m_reason == "already_settled");
            expect(fake.client.ready() && !fake.client.faulted());

            auto nf = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
            });
            expect(fake.state->waitForSent(4));
            const SentRequest n = fake.state->sentAt(3);
            expect(n.m_id > idB);
            fake.state->pushOk(n.m_id, nlohmann::json{{"windows", nlohmann::json::array()}});
            expect(nf.get().m_ok);
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::TypeText,
                                           nlohmann::json{{"window_id", "0x1"}, {"text", "AB"}});
            });
            expect(fake.state->waitForSent(2));
            const std::uint64_t idA = fake.state->sentAt(1).m_id;
            auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
            expect(fake.state->waitForSent(3));
            const std::uint64_t idB = fake.state->sentAt(2).m_id;
            fake.state->pushOk(idB, nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}});
            expect(cf.get().m_accepted);
            expect(af.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
            fake.state->pushOk(idA, nlohmann::json{{"sent_utf16_units", 2}});
            const CLFCuaCallResult ar = af.get();
            expect(ar.m_ok && ar.m_fromHelper);
            expect(ar.m_frame.m_result["sent_utf16_units"] == 2);
            expect(fake.client.ready() && !fake.client.faulted());
            expect(fake.client.activeOrdinaryId() == 0u);
        }
    };

    "CL-06：FakeClock 动作超时→本地 timeout/cancel；grace 内迟到成功只吸收不交付不改成功"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        const nlohmann::json params{{"window_id", "0x1"}, {"text", "AB"}};
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::TypeText, params) == 2500);
        auto af = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::TypeText, params);
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t idA = fake.state->sentAt(1).m_id;
        fake.clock->advance(2499);
        expect(!fake.client.faulted());
        expect(fake.state->sentCount() == 2u);
        fake.clock->advance(1); // 恰点 2500ms = parentWaitMs(2)
        const CLFCuaCallResult timeoutResult = af.get();
        expect(!timeoutResult.m_ok);
        expect(!timeoutResult.m_fromHelper);
        expect(timeoutResult.m_code == "CUA_TIMEOUT");
        expect(timeoutResult.m_timedOut);
        expect(!timeoutResult.m_dispatched.has_value()); // dispatched:null
        expect(timeoutResult.m_uncertain);
        expect(!timeoutResult.m_faulted);
        expect(fake.state->waitForSent(3));
        const SentRequest cancel = fake.state->sentAt(2);
        expect(cancel.m_method == CLFCuaMethod::Cancel);
        expect(cancel.m_id > idA);
        expect(cancel.m_params["target_id"] == idA);
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.client.activeOrdinaryId() == idA);
        expect(fake.client.generation() == 1u);

        fake.clock->advance(1999); // 2500 -> 4499, grace 截止为 4500
        expect(!fake.client.faulted());
        fake.state->pushOk(idA, nlohmann::json{{"sent_utf16_units", 2}}); // 迟到成功
        expect(eventually([&] {
            return fake.client.lateAbsorbedCount() == 1u && fake.client.activeOrdinaryId() == 0u;
        }));
        expect(fake.client.lateSuccessfulCount() == 1u);
        expect(timeoutResult.m_code == "CUA_TIMEOUT");
        expect(!timeoutResult.m_ok && timeoutResult.m_uncertain);
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.state->terminateCount() == 0);

        fake.clock->advance(10000); // 已收到迟到终态，grace 不再触发强杀
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.state->terminateCount() == 0);
        expect(fake.client.lateAbsorbedCount() == 1u);
        expect(fake.state->sentCount() == 3u); // 不重派 A

        auto cf = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
        });
        expect(fake.state->waitForSent(4));
        const SentRequest c = fake.state->sentAt(3);
        expect(c.m_method == CLFCuaMethod::ListWindows);
        expect(c.m_id > cancel.m_id);
        fake.state->pushOk(c.m_id, nlohmann::json{{"windows", nlohmann::json::array()}});
        expect(cf.get().m_ok);
    };

    "CL-07：默认预算边界（hello 3000 / screenshot 5000 / 输入 parentWait 2500）"_test = [] {
        using json = nlohmann::json;
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Hello, json::object()) == kHelloTimeoutMs);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Screenshot, json::object()) == kScreenshotTimeoutMs);
        expect(kHelloTimeoutMs == 3000 && kScreenshotTimeoutMs == 5000);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Click, json{{"window_id", "0x1"}}) ==
               parentWaitMs(clickPlannedEvents(true, 1)));
        expect(parentWaitMs(2) == 2500);
        expect(CLFCuaClient::defaultTimeoutMs(
                   CLFCuaMethod::Click, json{{"button", "left"}, {"count", 2}}) == parentWaitMs(4));
        expect(parentWaitMs(4) == 3000);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Click, json{{"button", "right"}}) == 2500);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Click, json{{"button", "middle"}}) == 2500);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Scroll, json::object()) == parentWaitMs(1));
        expect(parentWaitMs(1) == 2250);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::PressKey, json{{"key", "Delete"}}) == 2500);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::TypeText, json{{"text", "ABC"}}) ==
               parentWaitMs(3));
        expect(parentWaitMs(3) == 2750);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::TypeText, json{{"text", std::string(2048, 'a')}}) == 514000);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::TypeText, json{{"text", std::string(4096, 'a')}}) == 514000);
        expect(CLFCuaClient::defaultTimeoutMs(CLFCuaMethod::Shutdown, json::object()) == cancelGraceMs());
        expect(cancelGraceMs() == 2000);
    };

    "CL-07：hello 2999 仍等待、恰点 3000 超时→Faulted"_test = [] {
        FakeClient fake;
        std::atomic<bool> done{false};
        bool started = true;
        std::string err;
        std::thread starter([&] { started = fake.client.start(err); done = true; });
        expect(fake.state->waitForSent(1));
        fake.clock->advance(2999);
        expect(!done.load());
        expect(!fake.client.faulted());
        expect(fake.state->terminateCount() == 0);
        fake.clock->advance(1);
        starter.join();
        expect(done.load());
        expect(!started);
        expect(fake.client.faulted());
        expect(fake.client.faultCode() == "CUA_TIMEOUT");
        expect(err == "hello timeout");
        expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        {
            // 刚后：直接在 3001ms 推进，仍须超时（截止=3000，不能顺延）。
            FakeClient late;
            std::atomic<bool> lateDone{false};
            bool lateStarted = true;
            std::string lateErr;
            std::thread lateStarter([&] { lateStarted = late.client.start(lateErr); lateDone = true; });
            expect(late.state->waitForSent(1));
            late.clock->advance(kHelloTimeoutMs + 1);
            lateStarter.join();
            expect(lateDone.load());
            expect(!lateStarted);
            expect(late.client.faulted());
            expect(late.client.faultCode() == "CUA_TIMEOUT");
            expect(lateErr == "hello timeout");
            expect(eventually([&] { return late.state->terminateCount() >= 1; }));
        }
    };

    "CL-07：screenshot 4999 成功、恰点 9999 超时、超 1ms 也超时；迟到终态吸收"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        // 第一张：4999ms 仍合法，成功返回。
        auto f1 = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::Screenshot, nlohmann::json{{"window_id", "0x1"}});
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t id1 = fake.state->sentAt(1).m_id;
        fake.clock->advance(4999);
        fake.state->pushOk(id1, nlohmann::json{{"path", "C:/tmp/s1.png"}, {"width", 10}});
        const CLFCuaCallResult r1 = f1.get();
        expect(r1.m_ok && r1.m_fromHelper);
        expect(fake.clock->nowMs() == 4999u);

        // 第二张：4999+5000=9999 恰点超时，本地无 uncertain/dispatched。
        auto f2 = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::Screenshot, nlohmann::json{{"window_id", "0x1"}});
        });
        expect(fake.state->waitForSent(3));
        const std::uint64_t id2 = fake.state->sentAt(2).m_id;
        fake.clock->advance(5000);
        const CLFCuaCallResult r2 = f2.get();
        expect(!r2.m_ok && !r2.m_fromHelper && r2.m_code == "CUA_TIMEOUT");
        expect(r2.m_timedOut);
        expect(!r2.m_dispatched.has_value());
        expect(!r2.m_uncertain);
        expect(!r2.m_faulted);
        expect(fake.state->waitForSent(4));
        const SentRequest c2 = fake.state->sentAt(3);
        expect(c2.m_method == CLFCuaMethod::Cancel && c2.m_params["target_id"] == id2);
        // 迟到截图终态只吸收（无文件交互）；随后恢复 Ready 且可继续。
        fake.clock->advance(1999);
        fake.state->pushOk(id2, nlohmann::json{{"path", "C:/tmp/late.png"}});
        expect(eventually([&] {
            return fake.client.lateAbsorbedCount() == 1u && fake.client.activeOrdinaryId() == 0u;
        }));
        expect(fake.client.lateSuccessfulCount() == 1u);
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.clock->nowMs() == 11998u);

        // 第三张：再超出 1ms（相对本请求 deadline）也超时。
        auto f3 = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::Screenshot, nlohmann::json{{"window_id", "0x1"}});
        });
        expect(fake.state->waitForSent(5));
        const std::uint64_t id3 = fake.state->sentAt(4).m_id;
        fake.clock->advance(5001);
        const CLFCuaCallResult r3 = f3.get();
        expect(!r3.m_ok && r3.m_code == "CUA_TIMEOUT" && r3.m_timedOut);
        expect(!r3.m_dispatched.has_value() && !r3.m_uncertain);
        fake.state->pushOk(id3, nlohmann::json{{"path", "C:/tmp/late2.png"}});
        expect(eventually([&] { return fake.client.lateAbsorbedCount() == 2u; }));
        expect(fake.client.ready() && !fake.client.faulted());
    };

    "CL-07：输入默认 2500 恰点超时→cancel；无 ack/无终态，grace 2000 恰点强杀→Faulted"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        auto af = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::PressKey,
                                       nlohmann::json{{"window_id", "0x1"}, {"key", "Delete"}});
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t idA = fake.state->sentAt(1).m_id;
        fake.clock->advance(2499);
        expect(fake.state->sentCount() == 2u);
        fake.clock->advance(1);
        const CLFCuaCallResult ar = af.get();
        expect(!ar.m_ok && !ar.m_fromHelper && ar.m_code == "CUA_TIMEOUT");
        expect(ar.m_timedOut && ar.m_uncertain);
        expect(!ar.m_dispatched.has_value());
        expect(!ar.m_faulted);
        expect(fake.state->waitForSent(3));
        const SentRequest cancel = fake.state->sentAt(2);
        expect(cancel.m_method == CLFCuaMethod::Cancel);
        expect(cancel.m_id > idA && cancel.m_params["target_id"] == idA);
        expect(fake.client.ready());

        fake.clock->advance(1999); // 2500 -> 4499 < grace deadline 4500
        expect(!fake.client.faulted());
        expect(fake.client.ready());
        expect(fake.state->terminateCount() == 0);
        fake.clock->advance(1); // 恰点 4500
        expect(eventually([&] { return fake.client.faulted(); }));
        expect(fake.client.faultCode() == "CUA_TIMEOUT");
        expect(!fake.client.ready());
        expect(fake.client.state() == CLFCuaClientState::Faulted);
        expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        expect(fake.state->sentCount() == 3u);
        // 故障后可显式清理到 Stopped（不自动重启）。
        std::string cleanErr;
        expect(fake.client.shutdown(cleanErr));
        expect(fake.client.state() == CLFCuaClientState::Stopped);
    };

    "CL-07：grace 内已收 cancel ack 但目标终态不到，仍在 grace 恰点强杀"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        const nlohmann::json params{{"window_id", "0x1"}, {"text", "ABC"}};
        auto af = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::TypeText, params);
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t idA = fake.state->sentAt(1).m_id;
        fake.clock->advance(2750); // 3 chars parentWait
        const CLFCuaCallResult ar = af.get();
        expect(ar.m_code == "CUA_TIMEOUT" && ar.m_timedOut && ar.m_uncertain);
        expect(!ar.m_dispatched.has_value());
        expect(fake.state->waitForSent(3));
        const SentRequest cancel = fake.state->sentAt(2);
        expect(cancel.m_method == CLFCuaMethod::Cancel && cancel.m_params["target_id"] == idA);
        fake.state->pushOk(cancel.m_id, nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}});
        // cancelActive 复用已有 B，等其 ack；它到达证明 helper 的 ack 已在 grace 内被处理。
        const CLFCuaCancelResult ack = fake.client.cancelActive();
        expect(ack.m_received && ack.m_accepted && ack.m_reason == "cancel_requested");
        expect(ack.m_id == cancel.m_id && ack.m_targetId == idA);
        fake.clock->advance(1999); // 2750 -> 4749 < 4750
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.state->terminateCount() == 0);
        fake.clock->advance(1); // 恰点 4750：ack 已有但 A 终态不到
        expect(eventually([&] { return fake.client.faulted(); }));
        expect(fake.client.faultCode() == "CUA_TIMEOUT");
        expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        expect(fake.client.lateAbsorbedCount() == 0u);
    };

    "CL-07：目标终态先到但 cancel ack 缺失——到 cancel 截止不误 Faulted，仍 Ready"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        auto af = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t idA = fake.state->sentAt(1).m_id;
        auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
        expect(fake.state->waitForSent(3));
        fake.state->pushOk(idA, nlohmann::json{{"windows", nlohmann::json::array()}});
        const CLFCuaCallResult ar = af.get();
        expect(ar.m_ok && ar.m_fromHelper);
        expect(cf.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
        fake.clock->advance(2000); // cancel ack deadline：目标终态已到，无 ack 也不强杀
        const CLFCuaCancelResult cr = cf.get();
        expect(!cr.m_received);
        expect(cr.m_code == "CUA_TIMEOUT");
        expect(!cr.m_faulted);
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.state->terminateCount() == 0);
    };

    "CL-08：helper EOF/半帧/协议违规→等待者不永久阻塞、不确定错误、Faulted、可清理 join"_test = [] {
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::TypeText,
                                           nlohmann::json{{"window_id", "0x1"}, {"text", "AB"}});
            });
            expect(fake.state->waitForSent(2));
            fake.state->pushStatus(CLFCuaReadStatus::Eof, "helper EOF");
            const CLFCuaCallResult ar = af.get();
            expect(!ar.m_ok && !ar.m_fromHelper && ar.m_faulted);
            expect(ar.m_code == "CUA_HELPER_CRASHED");
            expect(!ar.m_dispatched.has_value());
            expect(ar.m_uncertain);
            expect(!ar.m_timedOut);
            expect(eventually([&] { return fake.client.faulted() && fake.state->terminateCount() >= 1; }));
            expect(fake.client.faultCode() == "CUA_HELPER_CRASHED");
            expect(!fake.client.ready());
            const std::size_t sentBefore = fake.state->sentCount();
            const CLFCuaCallResult rejected = fake.client.execute(CLFCuaMethod::ListWindows,
                                                                   nlohmann::json::object());
            expect(!rejected.m_ok && rejected.m_code == "CUA_NOT_READY" && rejected.m_faulted);
            expect(fake.state->sentCount() == sentBefore);
            std::string shutdownError;
            expect(fake.client.shutdown(shutdownError));
            expect(fake.client.state() == CLFCuaClientState::Stopped);
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::Click,
                                           nlohmann::json{{"window_id", "0x1"}, {"x", 1}, {"y", 1}});
            });
            expect(fake.state->waitForSent(2));
            fake.state->pushStatus(CLFCuaReadStatus::ProtocolError, "protocol: invalid UTF-8");
            const CLFCuaCallResult ar = af.get();
            expect(!ar.m_ok && ar.m_faulted && ar.m_fromHelper == false);
            expect(ar.m_code == "CUA_PROTOCOL_ERROR");
            expect(!ar.m_dispatched.has_value() && ar.m_uncertain);
            expect(eventually([&] { return fake.client.faulted() && fake.state->terminateCount() >= 1; }));
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            auto af = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::Screenshot, nlohmann::json{{"window_id", "0x1"}});
            });
            expect(fake.state->waitForSent(2));
            fake.state->pushStatus(CLFCuaReadStatus::Error, "truncated frame (EOF mid-frame)");
            const CLFCuaCallResult ar = af.get();
            expect(ar.m_code == "CUA_HELPER_CRASHED" && ar.m_faulted && ar.m_uncertain == false);
            expect(!ar.m_dispatched.has_value());
            expect(eventually([&] { return fake.client.faulted(); }));
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            fake.state->pushStatus(CLFCuaReadStatus::ProtocolError, "protocol: declared length exceeds limit");
            expect(eventually([&] { return fake.client.faulted(); }));
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
            expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        }
    };

    "CL-08：重复终态/未知 id/非响应帧→协议错 Faulted；先到的合法终态仍交付一次"_test = [] {
        {
            FakeClient fake;
            expect(startFake(fake));
            auto f = std::async(std::launch::async, [&] {
                return fake.client.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
            });
            expect(fake.state->waitForSent(2));
            const std::uint64_t id = fake.state->sentAt(1).m_id;
            fake.state->pushOk(id, nlohmann::json{{"windows", nlohmann::json::array()}});
            const CLFCuaCallResult first = f.get();
            expect(first.m_ok && first.m_fromHelper);
            fake.state->pushOk(id, nlohmann::json{{"windows", nlohmann::json::array()}}); // 重复终态
            expect(eventually([&] { return fake.client.faulted(); }));
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
            expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
            expect(fake.client.lateAbsorbedCount() == 0u);
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            fake.state->pushOk(987654, nlohmann::json::object()); // 未知 id
            expect(eventually([&] { return fake.client.faulted(); }));
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
            expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        }
        {
            FakeClient fake;
            expect(startFake(fake));
            CLFCuaFrame bogus;
            bogus.m_isResponse = false;
            bogus.m_id = 77;
            bogus.m_method = CLFCuaMethod::Hello;
            fake.state->pushFrame(bogus); // helper 不得向父发 request
            expect(eventually([&] { return fake.client.faulted(); }));
            expect(fake.client.faultCode() == "CUA_PROTOCOL_ERROR");
        }
    };

    "CL-09：正常 shutdown ack→EOF→Stopped；再次 start 为新 generation 且 id 从 1 重新分配"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        bool shut = false;
        std::string err;
        std::thread stopper([&] { shut = fake.client.shutdown(err); });
        expect(fake.state->waitForSent(2));
        const SentRequest shutdown = fake.state->sentAt(1);
        expect(shutdown.m_method == CLFCuaMethod::Shutdown && shutdown.m_id == 2u);
        expect(shutdown.m_params.is_object() && shutdown.m_params.empty());
        fake.state->pushOk(shutdown.m_id, nlohmann::json{{"status", "bye"}});
        fake.state->pushStatus(CLFCuaReadStatus::Eof);
        stopper.join();
        expect(shut && err.empty());
        expect(fake.client.state() == CLFCuaClientState::Stopped);
        expect(!fake.client.ready());
        expect(fake.client.generation() == 1u);
        expect(fake.state->terminateCount() == 0); // 正常退出不靠 Job 强杀

        fake.state->resetForNextSession();
        expect(startFake(fake));
        expect(fake.client.ready());
        expect(fake.client.generation() == 2u);
        expect(fake.state->sentAt(0).m_method == CLFCuaMethod::Hello);
        expect(fake.state->sentAt(0).m_id == 1u); // 新管道/新 generation 新 id 空间
        bool shut2 = false;
        std::string err2;
        std::thread stopper2([&] { shut2 = fake.client.shutdown(err2); });
        expect(fake.state->waitForSent(2));
        fake.state->pushOk(fake.state->sentAt(1).m_id, nlohmann::json{{"status", "bye"}});
        fake.state->pushStatus(CLFCuaReadStatus::Eof);
        stopper2.join();
        expect(shut2 && err2.empty());
        expect(fake.client.state() == CLFCuaClientState::Stopped);
    };

    "CL-09：在途先 cancel 等终态再 shutdown；部分 CANCELLED 映射不被 ack 替代"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        auto af = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::TypeText,
                                       nlohmann::json{{"window_id", "0x1"}, {"text", "ABCD"}});
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t idA = fake.state->sentAt(1).m_id;
        bool shut = false;
        std::string err;
        std::thread stopper([&] { shut = fake.client.shutdown(err); });
        expect(fake.state->waitForSent(3));
        const SentRequest cancel = fake.state->sentAt(2);
        expect(cancel.m_method == CLFCuaMethod::Cancel);
        expect(cancel.m_id > idA && cancel.m_params["target_id"] == idA);
        expect(fake.state->sentCount() == 3u); // A 未终态前不得发 shutdown
        fake.state->pushOk(cancel.m_id, nlohmann::json{{"accepted", true}, {"reason", "cancel_requested"}});
        fake.state->pushError(idA, "CUA_CANCELLED", true, true, 1, "");
        const CLFCuaCallResult ar = af.get();
        expect(!ar.m_ok && ar.m_code == "CUA_CANCELLED");
        expect(ar.m_dispatched.has_value() && *ar.m_dispatched);
        expect(ar.m_uncertain);
        expect(ar.m_sentUtf16Units.has_value() && *ar.m_sentUtf16Units == 1);
        expect(fake.state->waitForSent(4));
        const SentRequest shutdown = fake.state->sentAt(3);
        expect(shutdown.m_method == CLFCuaMethod::Shutdown);
        expect(shutdown.m_id > cancel.m_id);
        fake.state->pushOk(shutdown.m_id, nlohmann::json{{"status", "bye"}});
        fake.state->pushStatus(CLFCuaReadStatus::Eof);
        stopper.join();
        expect(shut && err.empty());
        expect(fake.client.state() == CLFCuaClientState::Stopped);
    };

    "CL-09：shutdown ack 超时→Job 强杀 Faulted；Faulted shutdown 可显式清理到 Stopped"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        bool shut = true;
        std::string err;
        std::thread stopper([&] { shut = fake.client.shutdown(err); });
        expect(fake.state->waitForSent(2));
        expect(fake.state->sentAt(1).m_method == CLFCuaMethod::Shutdown);
        fake.clock->advance(2000); // ack 等待上限恰点；无 ack
        stopper.join();
        expect(!shut);
        expect(err == "shutdown ack timeout");
        expect(fake.client.faulted());
        expect(fake.client.faultCode() == "CUA_TIMEOUT");
        expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        std::string cleanupError;
        expect(fake.client.shutdown(cleanupError));
        expect(fake.client.state() == CLFCuaClientState::Stopped);
    };

    "CL-09：shutdown 收 ack 后 helper 不退出→限时 Job 强杀 Faulted"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        std::atomic<bool> done{false};
        bool shut = true;
        std::string err;
        std::thread stopper([&] { shut = fake.client.shutdown(err); done = true; });
        expect(fake.state->waitForSent(2));
        fake.state->pushOk(fake.state->sentAt(1).m_id, nlohmann::json{{"status", "bye"}});
        // 不 push EOF：shutdown 在 ack 后的退出等待里，由 FakeClock 逐段推进触发超时。
        for (int i = 0; i < 100 && !done.load(); ++i) {
            fake.clock->advance(250);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        stopper.join();
        expect(done.load());
        expect(!shut);
        expect(err.find("shutdown exit timeout") != std::string::npos);
        expect(fake.client.faulted());
        expect(fake.client.faultCode() == "CUA_TIMEOUT");
        expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
    };

    "CL-07：外部 cancel 无 ack/无终态→grace 恰点强杀并同时唤醒 execute 与 cancel 挂起者"_test = [] {
        FakeClient fake;
        expect(startFake(fake));
        auto ef = std::async(std::launch::async, [&] {
            return fake.client.execute(CLFCuaMethod::TypeText,
                                       nlohmann::json{{"window_id", "0x1"}, {"text", "ABC"}});
        });
        expect(fake.state->waitForSent(2));
        const std::uint64_t idA = fake.state->sentAt(1).m_id;
        auto cf = std::async(std::launch::async, [&] { return fake.client.cancelActive(); });
        expect(fake.state->waitForSent(3));
        const SentRequest cancel = fake.state->sentAt(2);
        expect(cancel.m_method == CLFCuaMethod::Cancel && cancel.m_params["target_id"] == idA);
        expect(fake.clock->nowMs() == 0u);

        fake.clock->advance(1999); // cancel 在 t=0 发出，grace 截止=2000，动作自身预算=2750
        expect(ef.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
        expect(cf.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
        expect(fake.client.ready() && !fake.client.faulted());
        expect(fake.state->terminateCount() == 0);
        fake.clock->advance(1);

        const CLFCuaCallResult ar = ef.get();
        expect(!ar.m_ok && !ar.m_fromHelper && ar.m_faulted);
        expect(ar.m_code == "CUA_TIMEOUT" && ar.m_timedOut);
        expect(!ar.m_dispatched.has_value() && ar.m_uncertain);
        const CLFCuaCancelResult cr = cf.get();
        expect(!cr.m_received && cr.m_faulted);
        expect(cr.m_code == "CUA_TIMEOUT");
        expect(fake.client.faulted());
        expect(fake.client.faultCode() == "CUA_TIMEOUT");
        expect(!fake.client.ready());
        expect(eventually([&] { return fake.state->terminateCount() >= 1; }));
        expect(fake.state->sentCount() == 3u);
    };

#ifdef _WIN32
    "真实集成（_WIN32）：默认工厂/稳态时钟→独立读线程 hello、list_windows、错误映射、优雅 shutdown"_test = [] {
        CLFCuaClient real;
        std::string err;
        const bool started = real.start(err);
        expect(started);
        if (!started) return;
        expect(real.ready() && !real.faulted());
        expect(real.generation() == 1u);
        expect(real.processId() != 0u);
        expect(real.helperVersion().find("cua-helper-") == 0u);
        // HT-01：helper 启动即 Per-Monitor DPI awareness v2。
        expect(queryProcessDpiAwarenessV2(real.processId()) == 1);
        // CL-10：默认工厂只用与本测试可执行同目录的 helper，命令行固定为该绝对路径（无参数）。
        wchar_t selfPath[MAX_PATH]{};
        expect(GetModuleFileNameW(nullptr, selfPath, MAX_PATH) != 0);
        const std::wstring expectedHelper =
            (std::filesystem::path(selfPath).parent_path() / L"CLFCuaHelper.exe").wstring();
        expect(std::filesystem::exists(std::filesystem::path(expectedHelper)));
        std::wstring actualCommandLine;
        expect(queryProcessCommandLine(real.processId(), actualCommandLine));
        expect(actualCommandLine == expectedHelper);

        const CLFCuaCallResult list = real.execute(CLFCuaMethod::ListWindows, nlohmann::json::object());
        expect(list.m_ok && list.m_fromHelper);
        expect(list.m_id == 2u);
        expect(list.m_frame.m_result.contains("windows") && list.m_frame.m_result["windows"].is_array());
        expect(!list.m_dispatched.has_value() && !list.m_uncertain);
        // HT-02：list_windows 返回 environment 能力/锁屏摘要 + 受限窗口元数据，无裸 HWND。
        expect(list.m_frame.m_result.contains("environment") &&
               list.m_frame.m_result["environment"].is_object());
        if (list.m_frame.m_result.contains("environment")) {
            const auto& env = list.m_frame.m_result["environment"];
            expect(env.value("platform", "") == "windows");
            expect(env.contains("input_routes") && env["input_routes"].is_array() &&
                   env["input_routes"].size() == 1 && env["input_routes"][0] == "window_messages");
            expect(env.contains("session_locked") && env["session_locked"].is_boolean());
        }
        const auto& listed = list.m_frame.m_result["windows"];
        expect(listed.size() <= 100u);
        for (const auto& w : listed) {
            expect(w.is_object());
            expect(w.contains("window_id") && w["window_id"].is_string() &&
                   w["window_id"].get<std::string>().rfind("0x", 0) == 0);
            expect(w.contains("pid") && w["pid"].is_number_unsigned());
            expect(w.contains("title") && w["title"].is_string());
            expect(w.contains("app") && w["app"].is_string());
            expect(w.contains("client_width") && w["client_width"].is_number_integer() &&
                   w["client_width"].get<int>() > 0);
            expect(w.contains("client_height") && w["client_height"].is_number_integer() &&
                   w["client_height"].get<int>() > 0);
            expect(w.contains("minimized") && w["minimized"].is_boolean());
        }

        const CLFCuaCallResult bad = real.execute(
            CLFCuaMethod::Click, nlohmann::json{{"window_id", "0x1"}, {"x", 1}, {"y", 1}});
        expect(!bad.m_ok && bad.m_fromHelper);
        expect(bad.m_code == "CUA_INVALID_PARAMS");
        expect(bad.m_dispatched.has_value() && !*bad.m_dispatched);
        expect(!bad.m_uncertain && !bad.m_timedOut);
        expect(real.ready() && !real.faulted());
        expect(real.lastId() == bad.m_id);

        expect(real.shutdown(err));
        expect(err.empty());
        expect(real.state() == CLFCuaClientState::Stopped);
        expect(!real.ready());
        expect(real.generation() == 1u);
    };

    "PT-04/HT-09（_WIN32）：真实 helper 严格 schema——modifiers/额外字段/错类型零投递不崩、后续正常"_test = [] {
        g_realSlowCharEvent = nullptr;
        g_realSlowCharCount.store(0);
        g_realMouseDownCount.store(0);
        g_realKeyDownCount.store(0);
        g_realWheelCount.store(0);
        RealPumpWindow win(RealPumpWindow::uniqueClass(L"Schema"), realSlowCharProc);
        expect(win.m_hwnd != nullptr);
        if (win.m_hwnd) {
            const std::string wid = hwndIdString(win.m_hwnd);
            CLFCuaClient real;
            std::string err;
            const bool started = real.start(err);
            expect(started);
            if (started) {
                const auto isRejected = [](const CLFCuaCallResult& r, const char* code) {
                    return !r.m_ok && r.m_fromHelper && r.m_code == code &&
                           r.m_dispatched.has_value() && !*r.m_dispatched &&
                           !r.m_uncertain && !r.m_timedOut;
                };
                // 用户批准收窄 D5：首批单键无 modifiers；任何输入类出现 modifiers/未知字段
                // 必须前置 CUA_INPUT_UNSUPPORTED 且不向目标发送任何事件。
                const auto typeMods = real.execute(
                    CLFCuaMethod::TypeText,
                    nlohmann::json{{"window_id", wid}, {"text", "OK"},
                                   {"modifiers", nlohmann::json::array({"Ctrl"})}});
                expect(isRejected(typeMods, "CUA_INPUT_UNSUPPORTED"));
                expect(g_realSlowCharCount.load() == 0);
                const auto keyMods = real.execute(
                    CLFCuaMethod::PressKey,
                    nlohmann::json{{"window_id", wid}, {"key", "Delete"},
                                   {"modifiers", nlohmann::json::array({"Ctrl"})}});
                expect(isRejected(keyMods, "CUA_INPUT_UNSUPPORTED"));
                expect(g_realKeyDownCount.load() == 0);
                const auto clickMods = real.execute(
                    CLFCuaMethod::Click,
                    nlohmann::json{{"window_id", wid}, {"x", 1}, {"y", 1},
                                   {"button", "left"}, {"count", 1},
                                   {"modifiers", nlohmann::json::array()}});
                expect(isRejected(clickMods, "CUA_INPUT_UNSUPPORTED"));
                expect(g_realMouseDownCount.load() == 0);
                const auto scrollExtra = real.execute(
                    CLFCuaMethod::Scroll,
                    nlohmann::json{{"window_id", wid}, {"delta_x", 0}, {"delta_y", 1},
                                   {"screen_x", 0}, {"screen_y", 0}, {"modifiers", nlohmann::json::array()}});
                expect(isRejected(scrollExtra, "CUA_INPUT_UNSUPPORTED"));
                expect(g_realWheelCount.load() == 0);

                // 错类型不再让 nlohmann 抛异常杀 helper，而是稳定参数错误/保持 Ready。
                const auto badCount = real.execute(
                    CLFCuaMethod::Click,
                    nlohmann::json{{"window_id", wid}, {"x", 1}, {"y", 1}, {"count", "2"}});
                expect(isRejected(badCount, "CUA_INVALID_PARAMS"));
                expect(g_realMouseDownCount.load() == 0);
                const auto badButton = real.execute(
                    CLFCuaMethod::Click,
                    nlohmann::json{{"window_id", wid}, {"x", 1}, {"y", 1}, {"button", 7}});
                expect(isRejected(badButton, "CUA_INVALID_PARAMS"));
                const auto badDelta = real.execute(
                    CLFCuaMethod::Scroll,
                    nlohmann::json{{"window_id", wid}, {"delta_x", 0}, {"delta_y", "1"},
                                   {"screen_x", 0}, {"screen_y", 0}});
                expect(isRejected(badDelta, "CUA_INVALID_PARAMS"));
                expect(g_realWheelCount.load() == 0);

                const auto listExtra = real.execute(CLFCuaMethod::ListWindows,
                                                    nlohmann::json{{"unexpected", 1}});
                expect(isRejected(listExtra, "CUA_INVALID_PARAMS"));
                const auto unsafeShot = real.execute(
                    CLFCuaMethod::Screenshot,
                    nlohmann::json{{"window_id", wid}, {"file_name", "../escape.png"}});
                expect(isRejected(unsafeShot, "CUA_INVALID_PARAMS"));
                expect(real.ready() && !real.faulted());

                // helper 不崩、worker 状态复位，随后合法输入正常到达。
                const auto ok = real.execute(
                    CLFCuaMethod::TypeText, nlohmann::json{{"window_id", wid}, {"text", "Z"}});
                expect(ok.m_ok && ok.m_fromHelper);
                expect(ok.m_frame.m_result["sent_utf16_units"] == 1);
                expect(g_realSlowCharCount.load() == 1);
                expect(real.shutdown(err));
                expect(err.empty());
                expect(real.state() == CLFCuaClientState::Stopped);
            }
        }
        g_realSlowCharEvent = nullptr;
    };

    "真实集成（_WIN32）：新 Client 在途 TypeText cancel accepted→partial CANCELLED→同 helper 正常复用"_test = [] {
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        expect(ev != nullptr);
        if (!ev) return;
        g_realSlowCharEvent = ev;
        g_realSlowCharCount.store(0);
        RealPumpWindow win(RealPumpWindow::uniqueClass(L"Cancel"), realSlowCharProc);
        expect(win.m_hwnd != nullptr);
        if (win.m_hwnd) {
            const std::string wid = hwndIdString(win.m_hwnd);
            CLFCuaClient real;
            std::string err;
            const bool started = real.start(err);
            expect(started);
            if (started) {
                auto ef = std::async(std::launch::async, [&] {
                    return real.execute(CLFCuaMethod::TypeText,
                                        nlohmann::json{{"window_id", wid}, {"text", "ABCDE"}});
                });
                expect(WaitForSingleObject(ev, 3000) == WAIT_OBJECT_0);
                const CLFCuaCancelResult ack = real.cancelActive();
                expect(ack.m_received && ack.m_ok && ack.m_accepted);
                expect(ack.m_reason == "cancel_requested");
                expect(ack.m_targetId == 2u && ack.m_id == 3u);

                const CLFCuaCallResult ar = ef.get();
                expect(!ar.m_ok && ar.m_fromHelper && ar.m_code == "CUA_CANCELLED");
                expect(ar.m_id == ack.m_targetId);
                expect(ar.m_dispatched.has_value() && *ar.m_dispatched);
                expect(ar.m_uncertain);
                expect(ar.m_sentUtf16Units.has_value() && *ar.m_sentUtf16Units == 1);
                expect(!ar.m_timedOut && !ar.m_faulted);
                expect(g_realSlowCharCount.load() == 1);
                expect(real.ready() && !real.faulted());
                expect(real.activeOrdinaryId() == 0u);

                const CLFCuaCallResult ok = real.execute(
                    CLFCuaMethod::TypeText, nlohmann::json{{"window_id", wid}, {"text", "OK"}});
                expect(ok.m_ok && ok.m_fromHelper);
                expect(ok.m_frame.m_result["sent_utf16_units"] == 2);
                expect(g_realSlowCharCount.load() == 3);
                expect(real.ready() && !real.faulted());
                expect(real.shutdown(err));
                expect(err.empty());
                expect(real.state() == CLFCuaClientState::Stopped);
            }
        }
        g_realSlowCharEvent = nullptr;
        CloseHandle(ev);
    };

    "真实集成（_WIN32）：外部强杀 helper 进程→新 Client 读线程 EOF 唤醒在途→uncertain/HELPER_CRASHED/Faulted"_test = [] {
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        expect(ev != nullptr);
        if (!ev) return;
        g_realSlowCharEvent = ev;
        g_realSlowCharCount.store(0);
        RealPumpWindow win(RealPumpWindow::uniqueClass(L"Kill"), realSlowCharProc);
        expect(win.m_hwnd != nullptr);
        if (win.m_hwnd) {
            const std::string wid = hwndIdString(win.m_hwnd);
            CLFCuaClient real;
            std::string err;
            const bool started = real.start(err);
            expect(started);
            if (started) {
                const std::uint32_t pid = real.processId();
                HANDLE proc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                          FALSE, pid);
                expect(proc != nullptr);
                auto ef = std::async(std::launch::async, [&] {
                    return real.execute(CLFCuaMethod::TypeText,
                                        nlohmann::json{{"window_id", wid}, {"text", "ABCDEFGHIJ"}});
                });
                expect(WaitForSingleObject(ev, 3000) == WAIT_OBJECT_0);
                if (proc) expect(TerminateProcess(proc, 99) != 0);
                const CLFCuaCallResult ar = ef.get();
                expect(!ar.m_ok && !ar.m_fromHelper && ar.m_faulted);
                expect(ar.m_code == "CUA_HELPER_CRASHED");
                expect(!ar.m_dispatched.has_value() && ar.m_uncertain);
                expect(!ar.m_timedOut);
                expect(real.faulted() && !real.ready());
                expect(real.faultCode() == "CUA_HELPER_CRASHED");
                if (proc) {
                    expect(WaitForSingleObject(proc, 3000) == WAIT_OBJECT_0);
                    CloseHandle(proc);
                }
                std::string cleanupError;
                expect(real.shutdown(cleanupError));
                expect(real.state() == CLFCuaClientState::Stopped);
            }
        }
        g_realSlowCharEvent = nullptr;
        CloseHandle(ev);
    };

    "真实集成（_WIN32）：新 Client 在途 shutdown→先 cancel 得 partial CANCELLED→ack/退出→Stopped"_test = [] {
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        expect(ev != nullptr);
        if (!ev) return;
        g_realSlowCharEvent = ev;
        g_realSlowCharCount.store(0);
        RealPumpWindow win(RealPumpWindow::uniqueClass(L"Shutdown"), realSlowCharProc);
        expect(win.m_hwnd != nullptr);
        if (win.m_hwnd) {
            const std::string wid = hwndIdString(win.m_hwnd);
            CLFCuaClient real;
            std::string err;
            const bool started = real.start(err);
            expect(started);
            if (started) {
                auto ef = std::async(std::launch::async, [&] {
                    return real.execute(CLFCuaMethod::TypeText,
                                        nlohmann::json{{"window_id", wid}, {"text", "ABCDE"}});
                });
                expect(WaitForSingleObject(ev, 3000) == WAIT_OBJECT_0);
                bool shut = false;
                std::string shutErr;
                std::thread stopper([&] { shut = real.shutdown(shutErr); });
                const CLFCuaCallResult ar = ef.get();
                expect(!ar.m_ok && ar.m_fromHelper && ar.m_code == "CUA_CANCELLED");
                expect(ar.m_dispatched.has_value() && *ar.m_dispatched);
                expect(ar.m_uncertain);
                expect(ar.m_sentUtf16Units.has_value() && *ar.m_sentUtf16Units == 1);
                expect(g_realSlowCharCount.load() == 1);
                stopper.join();
                expect(shut);
                expect(shutErr.empty());
                expect(real.state() == CLFCuaClientState::Stopped);
                expect(!real.ready());
            }
        }
        g_realSlowCharEvent = nullptr;
        CloseHandle(ev);
    };

    "真实集成（_WIN32）：新 Win32Transport 的 Job 随 CLFCuaClient 析构关闭→未 shutdown 的 helper 被终止"_test = [] {
        HANDLE watched = nullptr;
        {
            auto holder = std::make_unique<CLFCuaClient>();
            std::string err;
            const bool started = holder->start(err);
            expect(started);
            if (started) {
                const std::uint32_t pid = holder->processId();
                expect(pid != 0u);
                watched = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                expect(watched != nullptr);
                const CLFCuaCallResult alive = holder->execute(CLFCuaMethod::ListWindows,
                                                                nlohmann::json::object());
                expect(alive.m_ok && alive.m_fromHelper);
                if (watched) expect(WaitForSingleObject(watched, 0) == WAIT_TIMEOUT);
                // 故意不调用 shutdown：holder 析构→Win32Transport Job 关闭→KILL_ON_JOB_CLOSE。
            }
            holder.reset();
        }
        if (watched) {
            expect(WaitForSingleObject(watched, 3000) == WAIT_OBJECT_0);
            DWORD code = STILL_ACTIVE;
            expect(GetExitCodeProcess(watched, &code) != 0);
            expect(code != STILL_ACTIVE);
            CloseHandle(watched);
        }
    };

#if defined(_WIN64)
    "CL-10（_WIN32）：新 Win32Transport 的继承句柄白名单——额外 inheritable Event 不在 helper 句柄表"_test = [] {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE sentinel = CreateEventW(&sa, TRUE, FALSE, nullptr);
        expect(sentinel != nullptr);
        if (!sentinel) return;
        DWORD flags = 0;
        expect(GetHandleInformation(sentinel, &flags) != 0);
        expect((flags & HANDLE_FLAG_INHERIT) != 0);

        CLFCuaClient real;
        std::string err;
        const bool started = real.start(err);
        expect(started);
        if (started) {
            expect(real.ready());
            // 自复制 sanity：CompareObjectHandles 能识别同一内核对象。
            HANDLE selfDup = nullptr;
            expect(DuplicateHandle(GetCurrentProcess(), sentinel, GetCurrentProcess(), &selfDup, 0,
                                   FALSE, DUPLICATE_SAME_ACCESS) != 0);
            expect(selfDup != nullptr);
            if (selfDup) {
                expect(compareObjectHandles(sentinel, selfDup) == 1);
                CloseHandle(selfDup);
            }
            // 若继承发生，子进程会保留相同数值的句柄且指向同一 Event。通过
            // PROCESS_DUP_HANDLE 复制该数值句柄（若存在）并用 CompareObjectHandles 核对；
            // 不存在/不可复制（未继承）或数值被无关对象占用（Compare=false）都不算继承。
            HANDLE child = OpenProcess(PROCESS_DUP_HANDLE, FALSE, real.processId());
            expect(child != nullptr);
            bool inheritedSameObject = false;
            bool duplicatedAnotherChildHandle = false;
            if (child) {
                std::vector<std::uintptr_t> childHandles;
                expect(collectProcessHandleValues(real.processId(), childHandles));
                const auto sentinelValue = reinterpret_cast<std::uintptr_t>(sentinel);
                for (const auto value : childHandles) {
                    if (value == sentinelValue) continue;
                    HANDLE someDup = nullptr;
                    if (DuplicateHandle(child, reinterpret_cast<HANDLE>(value), GetCurrentProcess(),
                                        &someDup, 0, FALSE, DUPLICATE_SAME_ACCESS) != 0 && someDup) {
                        duplicatedAnotherChildHandle = true;
                        CloseHandle(someDup);
                        break;
                    }
                }
                // 非空洞护栏：PROCESS_DUP_HANDLE 确实能复制该子进程的真实句柄。
                expect(duplicatedAnotherChildHandle);
                HANDLE childDup = nullptr;
                if (DuplicateHandle(child, sentinel, GetCurrentProcess(), &childDup, 0, FALSE,
                                    DUPLICATE_SAME_ACCESS) != 0 && childDup) {
                    const int compared = compareObjectHandles(sentinel, childDup);
                    expect(compared == 0); // 未继承：即便子进程数值碰巧占用同值句柄也非同一对象。
                    inheritedSameObject = compared == 1;
                    CloseHandle(childDup);
                }
                CloseHandle(child);
            }
            expect(!inheritedSameObject);
            expect(real.shutdown(err));
            expect(err.empty());
            expect(real.state() == CLFCuaClientState::Stopped);
        }
        CloseHandle(sentinel);
    };
#endif
#endif
};

int main() {}
