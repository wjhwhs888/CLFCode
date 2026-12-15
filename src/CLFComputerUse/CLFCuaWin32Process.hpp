// CLFCuaWin32Process.hpp — CUA 父侧真实 helper 进程/匿名管道/Job（设计 §6.1；C-low 切片）
// 仅同目录 helper、固定空参数、只继承 listed pipes、Job KILL_ON_JOB_CLOSE。
// 当前同步 request/response；读线程/FakeClock 超时/cancel/tombstone 仍未接入。

#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "CLFComputerUse/CLFCuaProtocol.hpp"
#include "CLFComputerUse/CLFCuaClient.hpp"

namespace CLF::CLFCua {
struct CLFCuaLateRecovery {
    bool m_targetTerminalReceived = false;
    bool m_targetOk = false;
    std::string m_targetErrorCode;
    bool m_cancelAckReceived = false;
    bool m_cancelAccepted = false;
    std::string m_cancelReason;
};
class CLFCuaWin32HelperProcess {
public:
    CLFCuaWin32HelperProcess() = default;
    ~CLFCuaWin32HelperProcess();
    CLFCuaWin32HelperProcess(const CLFCuaWin32HelperProcess&) = delete;
    CLFCuaWin32HelperProcess& operator=(const CLFCuaWin32HelperProcess&) = delete;
    bool start(const std::wstring& helperPath, std::string& error);
    // afterWrite(请求id) 在请求帧已写出、开始读响应前被调用；可用于等外部事件后由本方法
    // 立即发一条 cancel 控制帧。给出后必须同时收齐目标终态与 cancelAck 才返回。
    bool request(CLFCuaMethod method, const nlohmann::json& params, CLFCuaFrame& response, std::string& error,
                 const std::function<void(std::uint64_t)>& afterWrite = {}, CLFCuaFrame* cancelAck = nullptr);
    // 非阻塞排队普通请求；request 读循环按 id 分派并保存其响应，之后用 takeQueuedResponse 取。
    bool sendQueuedRequest(CLFCuaMethod method, const nlohmann::json& params, std::string& error);
    bool takeQueuedResponse(CLFCuaFrame& out);
    // 启动唯一握手：hello + validateHelloResult，默认 3s 墙钟上限；保存 helperVersion/sessionLocked。
    bool handshake(std::string& error);
    std::string helperVersion() const { return m_helperVersion; }
    bool sessionLocked() const { return m_sessionLocked; }
    bool ready() const { return m_process != nullptr && !m_helperVersion.empty() && !m_faulted; }
    bool faulted() const { return m_faulted; }
    std::uint64_t generation() const { return m_generation; } // 每次成功 start 递增，句柄/id空间不再复用
    bool shutdown(std::string& error);
    void terminate();   // TerminateJobObject（或进程兜底）并等待/释放；幂等
    void setReadTimeoutMs(unsigned timeoutMs) { m_readTimeoutMs = timeoutMs; } // 0=阻塞；真实墙钟轮询，不是FakeClock
    // 父已本地超时后：发 cancel(新id,target_id)，在 graceMs 内读迟到目标终态与独立 cancel ack。
    // 迟到成功只记录在 outcome.m_targetOk，不返回成功/不重派；两者都收到才 true。
    bool cancelAfterTimeout(std::uint64_t targetId, CLFCuaLateRecovery& outcome,
                            std::string& error, unsigned graceMs = 2000);
    // 超时恢复：grace内未收回目标终态+cancel ack 则立即 terminate Job（Fault 的进程层），返回 false。
    bool cancelOrTerminateAfterTimeout(std::uint64_t targetId, CLFCuaLateRecovery& outcome,
                                       std::string& error, unsigned graceMs = 2000);
    bool running() const { return m_process != nullptr; }
    std::uint32_t processId() const { return m_process ? GetProcessId(m_process) : 0; }
    std::uint64_t lastId() const { return m_lastId; }
    std::size_t lateAbsorbedCount() const { return m_pending.lateAbsorbedCount(); }
private:
    bool writeFrame(const std::vector<std::uint8_t>& bytes, std::string& error);
    bool readFrame(CLFCuaFrame& frame, std::string& error);
    HANDLE m_job = nullptr, m_process = nullptr, m_input = nullptr, m_output = nullptr;
    std::uint64_t m_lastId = 0;
    unsigned m_readTimeoutMs = 0;
    CLFCuaPendingTable m_pending;
    std::string m_helperVersion;
    bool m_sessionLocked = false;
    bool m_faulted = false;
    std::uint64_t m_generation = 0;
    std::vector<std::uint64_t> m_queuedIds;
    std::vector<CLFCuaFrame> m_queuedResponses;
};
} // namespace CLF::CLFCua
#endif
