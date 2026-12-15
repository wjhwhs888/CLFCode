// CLFCuaClient.cpp — pending/tombstone 状态机（不涉及真实进程/线程）

#include "CLFComputerUse/CLFCuaClient.hpp"

namespace CLF::CLFCua {

std::uint64_t CLFCuaPendingTable::allocateId() {
    return m_nextId++;
}

bool CLFCuaPendingTable::openOrdinary(std::uint64_t id) {
    if (m_entries.count(id) != 0) return false;
    m_entries.emplace(id, Entry{Kind::Ordinary, State::Active, 0});
    return true;
}

bool CLFCuaPendingTable::openCancel(std::uint64_t id, std::uint64_t targetId) {
    if (m_entries.count(id) != 0) return false;
    auto target = m_entries.find(targetId);
    if (target == m_entries.end()) return false;
    // 父本地超时后目标已是 tombstone，但仍须允许发 cancel 等迟到终态回收。
    if (target->second.m_kind != Kind::Ordinary ||
        (target->second.m_state != State::Active && target->second.m_state != State::Tombstone))
        return false;
    m_entries.emplace(id, Entry{Kind::Cancel, State::Active, targetId});
    return true;
}

CLFCuaDelivery CLFCuaPendingTable::terminalResponse(std::uint64_t id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end()) return CLFCuaDelivery::UnknownId;
    Entry& entry = it->second;
    if (entry.m_state == State::Settled) return CLFCuaDelivery::DuplicateActiveTerminal;
    if (entry.m_state == State::Tombstone) {
        ++m_lateAbsorbed;
        return CLFCuaDelivery::TombstoneAbsorbed;
    }
    entry.m_state = State::Settled;
    return entry.m_kind == Kind::Cancel ? CLFCuaDelivery::CancelAck : CLFCuaDelivery::Delivered;
}

bool CLFCuaPendingTable::markTimedOut(std::uint64_t id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || it->second.m_state != State::Active) return false;
    it->second.m_state = State::Tombstone;
    return true;
}

bool CLFCuaPendingTable::isActive(std::uint64_t id) const {
    auto it = m_entries.find(id);
    return it != m_entries.end() && it->second.m_state == State::Active;
}

bool CLFCuaPendingTable::isTombstone(std::uint64_t id) const {
    auto it = m_entries.find(id);
    return it != m_entries.end() && it->second.m_state == State::Tombstone;
}

std::size_t CLFCuaPendingTable::activeOrdinaryCount() const {
    std::size_t count = 0;
    for (const auto& [id, entry] : m_entries) {
        (void)id;
        if (entry.m_state == State::Active && entry.m_kind == Kind::Ordinary) ++count;
    }
    return count;
}

std::size_t CLFCuaPendingTable::activeCancelCount() const {
    std::size_t count = 0;
    for (const auto& [id, entry] : m_entries) {
        (void)id;
        if (entry.m_state == State::Active && entry.m_kind == Kind::Cancel) ++count;
    }
    return count;
}

} // namespace CLF::CLFCua
