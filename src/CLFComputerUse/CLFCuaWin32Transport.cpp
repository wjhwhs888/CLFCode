// CLFCuaWin32Transport.cpp — CLFCuaClient 的生产 Win32 传输（C-low）
// 只同目录 CLFCuaHelper.exe、固定命令行、匿名管道、仅列出继承端、Job KILL_ON_JOB_CLOSE。
// 读线程在 readFrame 上阻塞；terminate() 通过终止 Job 让管道 broken → 读线程唤醒。

#include "CLFComputerUse/CLFCuaClient.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "CLFTypes/CLFPlatform.hpp"

namespace CLF::CLFCua {
namespace {

std::wstring widenUtf8(const std::string& text) {
    if (text.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), needed);
    return out;
}

void closeHandle(HANDLE& handle) {
    if (handle) {
        CloseHandle(handle);
        handle = nullptr;
    }
}

class Win32Transport final : public ICLFCuaTransport {
public:
    Win32Transport(HANDLE job, HANDLE process, HANDLE input, HANDLE output, DWORD pid)
        : m_job(job), m_process(process), m_input(input), m_output(output), m_pid(pid) {}

    ~Win32Transport() override {
        terminate();
        closeHandle(m_input);
        closeHandle(m_output);
        closeHandle(m_process);
        closeHandle(m_job);
    }

    CLFCuaReadStatus readFrame(CLFCuaFrame& frame, std::string& error) override {
        error.clear();
        DWORD got = 0;
        bool eof = false;
        auto readExact = [&](char* dst, DWORD count) -> bool {
            DWORD total = 0;
            while (total < count) {
                DWORD chunk = 0;
                if (!ReadFile(m_output, dst + total, count - total, &chunk, nullptr)) {
                    const DWORD code = GetLastError();
                    if (code == ERROR_BROKEN_PIPE || code == ERROR_HANDLE_EOF) {
                        if (total == 0) eof = true;
                        else error = "truncated frame (pipe closed mid-frame)";
                        return false;
                    }
                    error = "ReadFile failed (" + std::to_string(code) + ")";
                    return false;
                }
                if (chunk == 0) {
                    if (total == 0) eof = true;
                    else error = "truncated frame (EOF mid-frame)";
                    return false;
                }
                total += chunk;
            }
            got = total;
            return true;
        };

        std::uint32_t length = 0;
        if (!readExact(reinterpret_cast<char*>(&length), 4)) {
            if (eof) {
                error = "helper EOF";
                return CLFCuaReadStatus::Eof;
            }
            return CLFCuaReadStatus::Error;
        }
        if (length == 0 || length > kMaxResponseBytes) {
            error = "protocol: bad response length";
            return CLFCuaReadStatus::ProtocolError;
        }
        std::vector<char> buffer(static_cast<std::size_t>(4) + length);
        std::memcpy(buffer.data(), &length, 4);
        if (!readExact(buffer.data() + 4, length)) return CLFCuaReadStatus::Error;
        const auto decoded = decodeFrame(std::string_view(buffer.data(), buffer.size()));
        if (decoded.m_status != CLFDecodeStatus::Ok) {
            error = decoded.m_error.empty() ? "protocol: response decode failed" : decoded.m_error;
            return CLFCuaReadStatus::ProtocolError;
        }
        if (!decoded.m_frame.m_isResponse) {
            error = "protocol: non-response frame from helper";
            return CLFCuaReadStatus::ProtocolError;
        }
        frame = decoded.m_frame;
        return CLFCuaReadStatus::Frame;
    }

    bool writeFrame(const std::vector<std::uint8_t>& bytes, std::string& error) override {
        error.clear();
        std::lock_guard<std::mutex> guard(m_writeMu);
        if (m_terminated.load()) {
            error = "transport terminated";
            return false;
        }
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            DWORD written = 0;
            if (!WriteFile(m_input, bytes.data() + offset,
                           static_cast<DWORD>(bytes.size() - offset), &written, nullptr) || written == 0) {
                error = "WriteFile failed (" + std::to_string(GetLastError()) + ")";
                return false;
            }
            offset += written;
        }
        return true;
    }

    bool waitForExit(unsigned timeoutMs) override {
        return m_process && WaitForSingleObject(m_process, timeoutMs) == WAIT_OBJECT_0;
    }

    bool exitCode(std::uint32_t& code) override {
        if (!m_process) return false;
        DWORD value = 0;
        if (!GetExitCodeProcess(m_process, &value)) return false;
        code = value;
        return true;
    }

    void terminate() override {
        if (!m_terminated.exchange(true)) {
            if (m_job) TerminateJobObject(m_job, 0);
            else if (m_process) TerminateProcess(m_process, 1);
        }
        if (m_process) WaitForSingleObject(m_process, 1000);
    }

    std::uint32_t processId() const override { return m_pid; }

private:
    std::mutex m_writeMu;
    std::atomic<bool> m_terminated{false};
    HANDLE m_job = nullptr;
    HANDLE m_process = nullptr;
    HANDLE m_input = nullptr;
    HANDLE m_output = nullptr;
    DWORD m_pid = 0;
};

class Win32ProcessFactory final : public ICLFCuaProcessFactory {
public:
    std::unique_ptr<ICLFCuaTransport> start(std::string& error) override {
        error.clear();
        const std::string dir = CLF::CLFCore::CLFPlatform::executableDir();
        if (dir.empty()) {
            error = "cannot resolve executable directory";
            return nullptr;
        }
        std::string pathUtf8 = dir;
        if (pathUtf8.back() != '\\' && pathUtf8.back() != '/') pathUtf8 += '\\';
        pathUtf8 += "CLFCuaHelper.exe";
        const std::wstring helperPath = widenUtf8(pathUtf8);
        if (helperPath.empty()) {
            error = "cannot encode helper path";
            return nullptr;
        }
        const DWORD attributes = GetFileAttributesW(helperPath.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            error = "helper executable not found: " + pathUtf8;
            return nullptr;
        }

        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE inR = nullptr, inW = nullptr, outR = nullptr, outW = nullptr, nul = nullptr;
        auto cleanup = [&] {
            closeHandle(inR);
            closeHandle(inW);
            closeHandle(outR);
            closeHandle(outW);
            closeHandle(nul);
        };
        if (!CreatePipe(&inR, &inW, &sa, 0) || !CreatePipe(&outR, &outW, &sa, 0)) {
            error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
            cleanup();
            return nullptr;
        }
        if (!SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0) ||
            !SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0)) {
            error = "SetHandleInformation failed (" + std::to_string(GetLastError()) + ")";
            cleanup();
            return nullptr;
        }
        nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (nul == INVALID_HANDLE_VALUE) {
            nul = nullptr;
            error = "open NUL failed (" + std::to_string(GetLastError()) + ")";
            cleanup();
            return nullptr;
        }

        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        std::vector<std::uint8_t> attrStorage(attrSize);
        auto* attr = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrStorage.data());
        if (!InitializeProcThreadAttributeList(attr, 1, 0, &attrSize)) {
            error = "InitializeProcThreadAttributeList failed (" + std::to_string(GetLastError()) + ")";
            cleanup();
            return nullptr;
        }
        HANDLE inherited[] = {inR, outW, nul};
        const bool attrOk = UpdateProcThreadAttribute(
            attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr) != FALSE;
        const DWORD attrError = attrOk ? 0 : GetLastError();

        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = inR;
        si.StartupInfo.hStdOutput = outW;
        si.StartupInfo.hStdError = nul;
        si.lpAttributeList = attr;
        std::wstring command = helperPath;
        PROCESS_INFORMATION processInfo{};
        BOOL created = FALSE;
        DWORD createError = 0;
        if (attrOk) {
            created = CreateProcessW(helperPath.c_str(), command.data(), nullptr, nullptr, TRUE,
                                     EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                     nullptr, nullptr, &si.StartupInfo, &processInfo);
            createError = created ? 0 : GetLastError();
        }
        DeleteProcThreadAttributeList(attr);
        closeHandle(inR);
        closeHandle(outW);
        closeHandle(nul);
        if (!attrOk) {
            error = "UpdateProcThreadAttribute failed (" + std::to_string(attrError) + ")";
            closeHandle(inW);
            closeHandle(outR);
            return nullptr;
        }
        if (!created) {
            error = "CreateProcessW failed (" + std::to_string(createError) + ") for " + pathUtf8;
            closeHandle(inW);
            closeHandle(outR);
            return nullptr;
        }

        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        const bool jobOk = job && SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                                           &limits, sizeof(limits)) &&
                           AssignProcessToJobObject(job, processInfo.hProcess);
        if (!jobOk) {
            const DWORD jobError = GetLastError();
            TerminateProcess(processInfo.hProcess, 1);
            WaitForSingleObject(processInfo.hProcess, 1000);
            CloseHandle(processInfo.hThread);
            CloseHandle(processInfo.hProcess);
            closeHandle(job);
            closeHandle(inW);
            closeHandle(outR);
            error = "job assign failed (" + std::to_string(jobError) + ")";
            return nullptr;
        }
        ResumeThread(processInfo.hThread);
        CloseHandle(processInfo.hThread);
        return std::make_unique<Win32Transport>(job, processInfo.hProcess, inW, outR, processInfo.dwProcessId);
    }
};

} // namespace

std::unique_ptr<ICLFCuaProcessFactory> makeDefaultCuaProcessFactory() {
    return std::make_unique<Win32ProcessFactory>();
}

} // namespace CLF::CLFCua

#endif // _WIN32
