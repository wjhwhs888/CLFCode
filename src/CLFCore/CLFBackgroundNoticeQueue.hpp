// CLFBackgroundNoticeQueue.hpp — B 后台完成通知的 pending/inflight/retry 纯状态
//
// UI 主线程/asyncSubmit worker 都会访问 → 内部 mutex。不依赖 FTXUI，可单测。
// pending --beginTurn()--> inflight
// completeTurn(true)  : 提交成功 → 丢弃 inflight
// completeTurn(false) : 未提交   → inflight 移回 pending 头部；最多重试 2 次，第 3 次失败丢弃

#pragma once

#include <algorithm>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "CLFTypes/CLFTypes.hpp"

namespace CLF::CLFCore {

class CLFBackgroundNoticeQueue {
public:
    enum class TurnEnd { Committed, Requeued, Dropped };
    static constexpr int kMaxRetry = 2;

    void addPending(std::vector<CLFBackgroundJobNotice> notices) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_pending.insert(m_pending.end(),
                         std::make_move_iterator(notices.begin()),
                         std::make_move_iterator(notices.end()));
    }

    std::size_t pendingCount() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_pending.size();
    }

    bool hasPending() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return !m_pending.empty();
    }

    bool hasInflight() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return !m_inflight.empty();
    }

    int retryCount() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_retry;
    }

    // 开始一个回合：把当前 pending 全部移入 inflight，返回要注入的通知副本。
    std::vector<CLFBackgroundJobNotice> beginTurn() {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (auto& n : m_pending) m_inflight.push_back(std::move(n));
        m_pending.clear();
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
        // inflight 移回 pending 头部（保持原顺序）
        std::vector<CLFBackgroundJobNotice> restored;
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
        m_inflight.clear();
        m_retry = 0;
    }

private:
    mutable std::mutex m_mutex;
    std::vector<CLFBackgroundJobNotice> m_pending;
    std::vector<CLFBackgroundJobNotice> m_inflight;
    int m_retry = 0;
};

} // namespace CLF::CLFCore
