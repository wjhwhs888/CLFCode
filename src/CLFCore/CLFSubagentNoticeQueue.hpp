// CLFSubagentNoticeQueue.hpp — S4 subagent 通知 pending/deferred/inflight/retry 状态机
// UI 主线程与 asyncSubmit worker 均访问 → 内部 mutex；不依赖 FTXUI，可单测。
// pending --beginTurn()--> inflight；deferred 只在普通用户输入时并入，不参与自动唤醒。
// completeTurn(true) 丢弃 inflight；false 回 pending 头部，最多重试 2 次后丢弃。

#pragma once

#include <algorithm>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

#include "CLFTypes/CLFTypes.hpp"

namespace CLF::CLFCore {

class CLFSubagentNoticeQueue {
public:
    enum class TurnEnd { Committed, Requeued, Dropped };
    static constexpr int kMaxRetry = 2;

    void addPending(std::vector<CLFSubagentNotice> notices) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_pending.insert(m_pending.end(), std::make_move_iterator(notices.begin()),
                         std::make_move_iterator(notices.end()));
    }
    void addDeferred(std::vector<CLFSubagentNotice> notices) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_deferred.insert(m_deferred.end(), std::make_move_iterator(notices.begin()),
                          std::make_move_iterator(notices.end()));
    }
    std::size_t pendingCount() const { std::lock_guard<std::mutex> lk(m_mutex); return m_pending.size(); }
    std::size_t deferredCount() const { std::lock_guard<std::mutex> lk(m_mutex); return m_deferred.size(); }
    bool hasPending() const { std::lock_guard<std::mutex> lk(m_mutex); return !m_pending.empty(); }
    bool hasDeferred() const { std::lock_guard<std::mutex> lk(m_mutex); return !m_deferred.empty(); }
    bool hasInflight() const { std::lock_guard<std::mutex> lk(m_mutex); return !m_inflight.empty(); }
    int retryCount() const { std::lock_guard<std::mutex> lk(m_mutex); return m_retry; }

    // includeDeferred=true：普通用户输入（pending + deferred 都进本回合）
    // includeDeferred=false：自动唤醒合成回合（只取 pending；deferred 留给下次用户输入）
    std::vector<CLFSubagentNotice> beginTurn(bool includeDeferred = true) {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (auto& n : m_pending) m_inflight.push_back(std::move(n));
        m_pending.clear();
        if (includeDeferred) {
            for (auto& n : m_deferred) m_inflight.push_back(std::move(n));
            m_deferred.clear();
        }
        return m_inflight;
    }

    TurnEnd completeTurn(bool committed) {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (committed) {
            m_inflight.clear();
            m_retry = 0;
            return TurnEnd::Committed;
        }
        if (m_inflight.empty()) {
            m_retry = 0;
            return TurnEnd::Committed;
        }
        ++m_retry;
        if (m_retry > kMaxRetry) {
            m_inflight.clear();
            m_retry = 0;
            return TurnEnd::Dropped;
        }
        // 未提交：inflight 移回 pending 头部（原顺序），deferred 不动。
        std::vector<CLFSubagentNotice> restored;
        restored.reserve(m_inflight.size() + m_pending.size());
        for (auto& n : m_inflight) restored.push_back(std::move(n));
        for (auto& n : m_pending) restored.push_back(std::move(n));
        m_pending = std::move(restored);
        m_inflight.clear();
        return TurnEnd::Requeued;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_pending.clear();
        m_deferred.clear();
        m_inflight.clear();
        m_retry = 0;
    }

private:
    mutable std::mutex m_mutex;
    std::vector<CLFSubagentNotice> m_pending;
    std::vector<CLFSubagentNotice> m_deferred;
    std::vector<CLFSubagentNotice> m_inflight;
    int m_retry = 0;
};

} // namespace CLF::CLFCore
