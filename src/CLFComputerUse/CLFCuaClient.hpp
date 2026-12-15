// CLFCuaClient.hpp — CUA 宿主客户端：独立持续读线程 + 条件队列 + 可注入时钟/传输
// （设计 v1.1 §2.2、§6.1/§6.2/§6.5；C-low）
//
// - CLFCuaPendingTable：与传输无关的 pending/tombstone 纯状态机（保留为已测纯逻辑）。
// - CLFCuaClient：生产用 Win32 进程/匿名管道/Job 传输 + 独立读线程；测试经由
//   ICLFCuaProcessFactory/ICLFCuaTransport/ICLFCuaClock 注入 FakeHelperTransport 与
//   CLFCuaFakeClock（不睡墙钟地精确驱动超时、cancel ack、tombstone 与 grace）。
// - 本文件不接触 core/tui，也不改变任何插件 ABI。

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "CLFComputerUse/CLFCuaClock.hpp"
#include "CLFComputerUse/CLFCuaProtocol.hpp"

namespace CLF::CLFCua {

enum class CLFCuaDelivery {
    Delivered,              // 活动普通请求的首个终态；调用方消费结果
    CancelAck,              // 活动 cancel 的 ack；不代替目标请求终态
    DuplicateActiveTerminal,// 已结算 id 的重复终态 → 协议错
    UnknownId,              // 无对应 pending 的终态 → 协议错
    TombstoneAbsorbed,      // 超时/取消后已结算 id 的合法迟到终态：只计数不回调成功
};

class CLFCuaPendingTable {
public:
    std::uint64_t allocateId();                    // 单调唯一，永不复用
    bool openOrdinary(std::uint64_t id);           // 普通请求（含 hello/screenshot/输入）
    bool openCancel(std::uint64_t id, std::uint64_t targetId);
    CLFCuaDelivery terminalResponse(std::uint64_t id);
    bool markTimedOut(std::uint64_t id);           // 活动项 → 迟到吸收 tombstone
    bool isActive(std::uint64_t id) const;
    bool isTombstone(std::uint64_t id) const;
    std::size_t activeOrdinaryCount() const;
    std::size_t activeCancelCount() const;
    std::size_t lateAbsorbedCount() const { return m_lateAbsorbed; }

private:
    enum class Kind { Ordinary, Cancel };
    enum class State { Active, Settled, Tombstone };
    struct Entry {
        Kind m_kind = Kind::Ordinary;
        State m_state = State::Active;
        std::uint64_t m_targetId = 0;
    };
    std::uint64_t m_nextId = 1;
    std::map<std::uint64_t, Entry> m_entries;
    std::size_t m_lateAbsorbed = 0;
};

// ---------------------------------------------------------------------------
// 可注入传输边界（设计 §2.2）。Fake 只在测试构造时注入；生产不提供路径覆盖。
// ---------------------------------------------------------------------------

enum class CLFCuaReadStatus { Frame, Eof, Error, ProtocolError };

class ICLFCuaTransport {
public:
    virtual ~ICLFCuaTransport() = default;
    // 阻塞读下一帧；可由另一线程调用 terminate() 唤醒。Eof/Error/ProtocolError
    // 只返回一次后读线程应结束。Eof=连接关闭；Error=IO 失败/半帧；ProtocolError=
    // 超长/坏 JSON/非法 UTF-8/非 response 等协议违规（→ CUA_PROTOCOL_ERROR Faulted）。
    virtual CLFCuaReadStatus readFrame(CLFCuaFrame& frame, std::string& error) = 0;
    // 线程安全地写完整帧（调用方已编码）。
    virtual bool writeFrame(const std::vector<std::uint8_t>& bytes, std::string& error) = 0;
    virtual bool waitForExit(unsigned timeoutMs) = 0;
    virtual bool exitCode(std::uint32_t& code) = 0;
    virtual void terminate() = 0;                  // 幂等；终止并唤醒阻塞读
    virtual std::uint32_t processId() const = 0;
};

class ICLFCuaProcessFactory {
public:
    virtual ~ICLFCuaProcessFactory() = default;
    // 生产实现固定 executableDir()/CLFCuaHelper.exe 且无参数；测试实现返回 Fake。
    virtual std::unique_ptr<ICLFCuaTransport> start(std::string& error) = 0;
};

// 默认生产工厂（Windows 为 CreateProcessW + HANDLE_LIST + Job）；其他平台返回空。
std::unique_ptr<ICLFCuaProcessFactory> makeDefaultCuaProcessFactory();

enum class CLFCuaClientState { Stopped, Starting, Ready, Stopping, Faulted };

// 归一化调用结果：helper 终态响应或宿主本地合成错误（busy/not-ready/timeout/fault）。
// m_dispatched 是三态：nullopt = 未知/无该字段；true/false = helper 确认或本地证明。
struct CLFCuaCallResult {
    bool m_ok = false;
    bool m_fromHelper = false;                    // true=有该 id 的 helper 终态响应
    CLFCuaFrame m_frame{};                        // m_fromHelper 时有效
    std::string m_code;                           // 失败稳定错误码
    std::string m_message;
    std::optional<bool> m_dispatched;
    bool m_uncertain = false;
    std::optional<int> m_sentUtf16Units;
    bool m_timedOut = false;                      // 宿主本地超时（不表示 helper 未处理）
    bool m_faulted = false;                       // 本次结果伴随客户端 Faulted
    std::uint64_t m_id = 0;
};

// cancel 是独立控制请求（新 id B / target A）；其 ack 不代替 A 的终态。
struct CLFCuaCancelResult {
    bool m_received = false;                      // 是否收到 helper 的 B ack
    bool m_ok = false;                            // B 响应 ok:true
    bool m_accepted = false;                      // result.accepted
    std::string m_reason;                         // result.reason 或错误码
    std::string m_code;                           // 本地/helper 失败码
    std::string m_message;
    bool m_faulted = false;
    std::uint64_t m_id = 0;                       // cancel 自己的 id B
    std::uint64_t m_targetId = 0;
};

class CLFCuaClient {
public:
    CLFCuaClient();
    CLFCuaClient(std::unique_ptr<ICLFCuaProcessFactory> factory, std::shared_ptr<ICLFCuaClock> clock);
    ~CLFCuaClient();
    CLFCuaClient(const CLFCuaClient&) = delete;
    CLFCuaClient& operator=(const CLFCuaClient&) = delete;

    // 启动唯一握手 hello（默认 3000ms，由注入时钟驱动）。成功才 Ready。
    // 失败/超时/谎报：终止子进程、读线程可 join、保持 Faulted 且不自动重启。
    bool start(std::string& error);
    // 默认超时按批准预算公式推导；-1 表示使用默认。
    CLFCuaCallResult execute(CLFCuaMethod method, const nlohmann::json& params, int timeoutMs = -1);
    // 在普通请求 A 在途（含已 tombstone 等迟到终态）时发送 cancel B 并等其 ack。
    // 与 execute 并发安全；阻塞至 ack、Faulted 或 cancel grace 到期。
    CLFCuaCancelResult cancelActive();
    // 优雅关闭：无在途时直接 shutdown；有普通请求先 cancel 等其终态/grace。
    // ack 后限时等读线程 EOF；超时/失败 Job 强杀并 Faulted。成功后 Stopped 可再 start。
    bool shutdown(std::string& error);

    CLFCuaClientState state() const;
    bool ready() const;
    bool faulted() const;
    std::string helperVersion() const;
    bool sessionLocked() const;
    std::uint64_t generation() const;
    std::uint64_t lastId() const;
    std::size_t lateAbsorbedCount() const;
    std::size_t lateSuccessfulCount() const;
    std::string faultCode() const;
    std::string faultReason() const;
    std::uint64_t activeOrdinaryId() const;
    std::uint32_t processId() const;

    // 按批准预算公式（CLFCuaTypes.hpp）与参数形状计算默认父侧等待上限；负值/未知 0。
    static int defaultTimeoutMs(CLFCuaMethod method, const nlohmann::json& params);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace CLF::CLFCua
