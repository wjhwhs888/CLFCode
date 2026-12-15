// CLFCuaWin32Process.cpp — 真实 CreateProcessW + PROC_THREAD_ATTRIBUTE_HANDLE_LIST + Job
#include "CLFComputerUse/CLFCuaWin32Process.hpp"
#ifdef _WIN32
#include <algorithm>
#include <cstring>
namespace CLF::CLFCua {
namespace {
void closeHandle(HANDLE& h) { if (h) { CloseHandle(h); h = nullptr; } }
}
void CLFCuaWin32HelperProcess::terminate() {
    closeHandle(m_input); closeHandle(m_output);
    if (m_process) {
        if (m_job) TerminateJobObject(m_job, 0);
        else TerminateProcess(m_process, 0);
        WaitForSingleObject(m_process, 1000);
        closeHandle(m_process);
    }
    closeHandle(m_job);
}
CLFCuaWin32HelperProcess::~CLFCuaWin32HelperProcess() { terminate(); }
bool CLFCuaWin32HelperProcess::start(const std::wstring& helperPath, std::string& error) {
    if (m_process) { error = "already started"; return false; }
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE inR = nullptr, inW = nullptr, outR = nullptr, outW = nullptr, nul = nullptr;
    auto fail = [&]() { closeHandle(inR); closeHandle(inW); closeHandle(outR); closeHandle(outW); closeHandle(nul); error = "start failed"; return false; };
    if (!CreatePipe(&inR, &inW, &sa, 0) || !CreatePipe(&outR, &outW, &sa, 0)) return fail();
    SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul == INVALID_HANDLE_VALUE) { nul = nullptr; return fail(); }
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<std::uint8_t> attrStorage(attrSize);
    auto attr = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrStorage.data());
    if (!InitializeProcThreadAttributeList(attr, 1, 0, &attrSize)) return fail();
    HANDLE inherited[] = {inR, outW, nul};
    if (!UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr)) {
        DeleteProcThreadAttributeList(attr); return fail();
    }
    STARTUPINFOEXW si{}; si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = inR; si.StartupInfo.hStdOutput = outW; si.StartupInfo.hStdError = nul;
    si.lpAttributeList = attr;
    std::wstring cmd = helperPath;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(helperPath.c_str(), cmd.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si.StartupInfo, &pi);
    const DWORD createErr = GetLastError();
    DeleteProcThreadAttributeList(attr);
    closeHandle(inR); closeHandle(outW); closeHandle(nul);
    if (!ok) { closeHandle(inW); closeHandle(outR); error = "CreateProcessW " + std::to_string(createErr); return false; }
    m_job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    const bool jobOk = m_job && SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
                       AssignProcessToJobObject(m_job, pi.hProcess);
    if (!jobOk) { TerminateProcess(pi.hProcess, 0); WaitForSingleObject(pi.hProcess, 1000); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); closeHandle(m_job); closeHandle(inW); closeHandle(outR); error = "job assign failed"; return false; }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    m_process = pi.hProcess; m_input = inW; m_output = outR; m_lastId = 0; m_pending = CLFCuaPendingTable();
    m_helperVersion.clear(); m_sessionLocked = false; m_faulted = false; ++m_generation; return true;
}
bool CLFCuaWin32HelperProcess::writeFrame(const std::vector<std::uint8_t>& bytes, std::string& error) {
    std::size_t off = 0;
    while (off < bytes.size()) { DWORD written = 0; if (!WriteFile(m_input, bytes.data() + off, static_cast<DWORD>(bytes.size() - off), &written, nullptr) || !written) { error = "WriteFile failed"; return false; } off += written; }
    return true;
}
bool CLFCuaWin32HelperProcess::readFrame(CLFCuaFrame& frame, std::string& error) {
    std::uint32_t len = 0;
    const ULONGLONG deadline = m_readTimeoutMs ? GetTickCount64() + m_readTimeoutMs : 0;
    auto readExact = [&](void* dst, DWORD n) {
        DWORD off = 0; auto* p = static_cast<char*>(dst);
        while (off < n) {
            if (m_readTimeoutMs) {
                DWORD available = 0;
                if (!PeekNamedPipe(m_output, nullptr, 0, nullptr, &available, nullptr)) return false;
                if (available == 0) {
                    if (GetTickCount64() >= deadline) { error = "timeout"; return false; }
                    Sleep(1);
                    continue;
                }
                const DWORD ask = available < (n - off) ? available : (n - off);
                DWORD r = 0;
                if (!ReadFile(m_output, p + off, ask, &r, nullptr) || !r) return false;
                off += r;
                continue;
            }
            DWORD r = 0;
            if (!ReadFile(m_output, p + off, n - off, &r, nullptr) || !r) return false;
            off += r;
        }
        return true;
    };
    if (!readExact(&len, 4)) { if (error.empty()) error = "EOF reading header"; return false; }
    if (len == 0 || len > kMaxResponseBytes) { error = "bad length"; return false; }
    std::vector<char> b(4 + len); std::memcpy(b.data(), &len, 4);
    if (!readExact(b.data() + 4, len)) { if (error.empty()) error = "EOF reading body"; return false; }
    const auto d = decodeFrame(std::string_view(b.data(), b.size()));
    if (d.m_status != CLFDecodeStatus::Ok || !d.m_frame.m_isResponse) { error = d.m_error.empty() ? "bad response" : d.m_error; return false; }
    frame = d.m_frame; return true;
}
bool CLFCuaWin32HelperProcess::request(CLFCuaMethod method, const nlohmann::json& params, CLFCuaFrame& response, std::string& error,
                                       const std::function<void(std::uint64_t)>& afterWrite, CLFCuaFrame* cancelAck) {
    if (m_faulted) { error = "faulted"; return false; }
    if (!m_process) { error = "not started"; return false; }
    if (method == CLFCuaMethod::Hello && !m_helperVersion.empty()) { error = "already ready"; return false; }
    if (method != CLFCuaMethod::Hello && m_helperVersion.empty()) { error = "not ready"; return false; }
    const auto id = m_pending.allocateId();
    m_lastId = id;
    if (!m_pending.openOrdinary(id)) { error = "pending open failed"; return false; }
    std::vector<std::uint8_t> out;
    if (!encodeRequest(id, method, params, out, error)) return false;
    if (!writeFrame(out, error)) return false;
    std::uint64_t cancelId = 0;
    if (afterWrite) {
        afterWrite(id);
        cancelId = m_pending.allocateId();
        m_lastId = cancelId;
        if (!m_pending.openCancel(cancelId, id)) { error = "cancel pending open failed"; return false; }
        std::vector<std::uint8_t> cancelOut;
        if (!encodeRequest(cancelId, CLFCuaMethod::Cancel, nlohmann::json{{"target_id", id}}, cancelOut, error) ||
            !writeFrame(cancelOut, error)) return false;
    }
    bool targetDone = false, cancelDone = cancelId == 0;
    while (!targetDone || !cancelDone) {
        CLFCuaFrame r;
        if (!readFrame(r, error)) {
            if (error == "timeout" && !targetDone) m_pending.markTimedOut(id);
            return false;
        }
        if (r.m_id == id && !targetDone) {
            if (m_pending.terminalResponse(id) != CLFCuaDelivery::Delivered) { error = "pending terminal state"; return false; }
            response = r;
            targetDone = true;
        } else if (cancelId != 0 && r.m_id == cancelId && !cancelDone) {
            if (m_pending.terminalResponse(cancelId) != CLFCuaDelivery::CancelAck) { error = "cancel ack state"; return false; }
            if (cancelAck) *cancelAck = r;
            cancelDone = true;
        } else if (std::find(m_queuedIds.begin(), m_queuedIds.end(), r.m_id) != m_queuedIds.end()) {
            if (m_pending.terminalResponse(r.m_id) != CLFCuaDelivery::Delivered) { error = "queued response state"; return false; }
            m_queuedIds.erase(std::remove(m_queuedIds.begin(), m_queuedIds.end(), r.m_id), m_queuedIds.end());
            m_queuedResponses.push_back(r);
        } else { error = "unexpected response id"; return false; }
    }
    if (method == CLFCuaMethod::Hello) {
        if (!response.m_ok) { m_faulted = true; return true; }  // 调用方/handshake检查 !ok
        std::string helloError;
        if (!validateHelloResult(response.m_result, helloError)) {
            m_faulted = true; error = helloError; return false;
        }
        m_helperVersion = response.m_result["helperVersion"].get<std::string>();
        m_sessionLocked = response.m_result["session_locked"].get<bool>();
    }
    return true;
}
bool CLFCuaWin32HelperProcess::sendQueuedRequest(CLFCuaMethod method, const nlohmann::json& params, std::string& error) {
    if (m_faulted) { error = "faulted"; return false; }
    if (!m_process) { error = "not started"; return false; }
    if (m_helperVersion.empty()) { error = "not ready"; return false; }
    if (method == CLFCuaMethod::Hello || method == CLFCuaMethod::Shutdown || method == CLFCuaMethod::Cancel) {
        error = "not an ordinary queued method"; return false;
    }
    const auto id = m_pending.allocateId();
    m_lastId = id;
    if (!m_pending.openOrdinary(id)) { error = "pending open failed"; return false; }
    std::vector<std::uint8_t> out;
    if (!encodeRequest(id, method, params, out, error) || !writeFrame(out, error)) return false;
    m_queuedIds.push_back(id);
    return true;
}
bool CLFCuaWin32HelperProcess::takeQueuedResponse(CLFCuaFrame& out) {
    if (m_queuedResponses.empty()) return false;
    out = m_queuedResponses.front();
    m_queuedResponses.erase(m_queuedResponses.begin());
    return true;
}
bool CLFCuaWin32HelperProcess::handshake(std::string& error) {
    if (!m_process) { error = "not started"; return false; }
    if (m_faulted) { error = "faulted"; return false; }
    if (!m_helperVersion.empty()) { error = "already ready"; return false; }
    const unsigned old = m_readTimeoutMs;
    m_readTimeoutMs = 3000;
    CLFCuaFrame r;
    const bool got = request(CLFCuaMethod::Hello, nlohmann::json::object(), r, error);
    m_readTimeoutMs = old;
    if (!got) { m_faulted = true; return false; }
    if (!r.m_ok) { error = "hello error " + r.m_error.m_code; m_faulted = true; return false; }
    if (!validateHelloResult(r.m_result, error)) { m_faulted = true; return false; }
    if (m_helperVersion.empty()) { error = "hello metadata missing"; m_faulted = true; return false; }
    return true;
}
bool CLFCuaWin32HelperProcess::shutdown(std::string& error) {
    if (!m_process) return true;
    CLFCuaFrame r;
    const unsigned oldTimeout = m_readTimeoutMs;
    m_readTimeoutMs = 2000;   // ack 等待也有界，不能无限阻塞 /exit
    const bool acked = request(CLFCuaMethod::Shutdown, nlohmann::json::object(), r, error);
    m_readTimeoutMs = oldTimeout;
    if (!acked || !r.m_ok) {
        if (acked) error = "shutdown error";
        terminate();
        m_faulted = true;
        return false;
    }
    if (WaitForSingleObject(m_process, 2000) != WAIT_OBJECT_0) {
        // 正常 ack 后仍不退出：有界等待耗尽则 Job 强杀并标记 Fault，不能谎报正常关闭。
        terminate();
        m_faulted = true;
        error = "shutdown timeout";
        return false;
    }
    closeHandle(m_input); closeHandle(m_output); closeHandle(m_process); closeHandle(m_job);
    return true;
}
bool CLFCuaWin32HelperProcess::cancelAfterTimeout(std::uint64_t targetId, CLFCuaLateRecovery& outcome,
                                                   std::string& error, unsigned graceMs) {
    outcome = {};
    if (!m_process) { error = "not started"; return false; }
    const auto cancelId = m_pending.allocateId();
    m_lastId = cancelId;
    if (!m_pending.openCancel(cancelId, targetId)) { error = "cancel pending open failed"; return false; }
    std::vector<std::uint8_t> out;
    if (!encodeRequest(cancelId, CLFCuaMethod::Cancel, nlohmann::json{{"target_id", targetId}}, out, error)) return false;
    if (!writeFrame(out, error)) return false;
    const unsigned oldTimeout = m_readTimeoutMs;
    m_readTimeoutMs = graceMs;
    bool ok = true;
    while (!(outcome.m_targetTerminalReceived && outcome.m_cancelAckReceived)) {
        CLFCuaFrame r;
        if (!readFrame(r, error)) { ok = false; break; }
        if (r.m_id == targetId) {
            if (m_pending.terminalResponse(targetId) != CLFCuaDelivery::TombstoneAbsorbed) {
                error = "late target not tombstoned"; ok = false; break;
            }
            outcome.m_targetTerminalReceived = true;
            outcome.m_targetOk = r.m_ok;   // tombstone：只记录供诊断，不交给调用方当成功
            outcome.m_targetErrorCode = r.m_ok ? "" : r.m_error.m_code;
        } else if (r.m_id == cancelId) {
            if (m_pending.terminalResponse(cancelId) != CLFCuaDelivery::CancelAck) {
                error = "cancel ack state"; ok = false; break;
            }
            outcome.m_cancelAckReceived = true;
            if (r.m_ok) {
                outcome.m_cancelAccepted = r.m_result.value("accepted", false);
                outcome.m_cancelReason = r.m_result.value("reason", "");
            } else outcome.m_cancelReason = r.m_error.m_code;
        } else { error = "unexpected late response id"; ok = false; break; }
    }
    m_readTimeoutMs = oldTimeout;
    return ok;
}
bool CLFCuaWin32HelperProcess::cancelOrTerminateAfterTimeout(std::uint64_t targetId, CLFCuaLateRecovery& outcome,
                                                              std::string& error, unsigned graceMs) {
    if (cancelAfterTimeout(targetId, outcome, error, graceMs)) return true;
    terminate();   // grace/读错误用尽：Job 强杀，进程层 Fault；上层状态机仍须自行置 Faulted
    m_faulted = true;
    return false;
}
} // namespace CLF::CLFCua
#endif
