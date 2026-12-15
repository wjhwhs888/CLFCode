// CLFCuaClient.hpp — CUA client pending/tombstone 状态机（设计 v1.1 §2.2/§6.2；C-low）
// 本切片只实现与传输无关的确定性 pending 表；Windows Job/管道/读线程/真实时钟
// 与 ICLFCuaTransport 注入在后续切片接入。此表不接触任何 Win32 句柄。

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>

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

} // namespace CLF::CLFCua
