// CLFActivityHub.cpp — 只读活动源聚合实现（设计 v1.2 §13.5）

#include "CLFView/CLFActivityHub.hpp"

#include <utility>

namespace CLF::CLFView {

using CLF::CLFTypes::CLFActivityItem;
using CLF::CLFTypes::CLFActivityKind;
using CLF::CLFTypes::CLFActivitySnapshot;
using CLF::CLFTypes::ICLFActivitySource;

bool CLFActivityHub::accepts(const Entry& e, const CLFActivitySnapshot& snap) {
    if (!e.m_hasAccepted) return true;           // 首次快照（含 rev0）接受
    if (snap.m_epoch > e.m_lastEpoch) return true;   // 新 epoch 无条件全量替换
    if (snap.m_epoch < e.m_lastEpoch) return false;  // 旧 epoch 迟到忽略
    return snap.m_revision > e.m_lastRevision;   // 同 epoch 只接受严格更大 revision
}

CLFActivityHub::SourceId CLFActivityHub::registerSource(
    std::shared_ptr<ICLFActivitySource> source) {
    if (!source) return 0;
    std::lock_guard<std::mutex> lk(m_mutex);
    Entry e;
    e.m_id = m_nextSourceId++;
    e.m_source = std::move(source);
    m_entries.push_back(std::move(e));
    return m_entries.back().m_id;
}

void CLFActivityHub::rebuildLocked() {
    std::vector<CLFActivityItem> items;
    for (const auto& e : m_entries) {
        if (!e.m_hasAccepted) continue;
        items.insert(items.end(), e.m_accepted.m_items.begin(), e.m_accepted.m_items.end());
    }
    // Hub aggregate revision 仅表示聚合视图变化次数；每次接受/注销重建后递增
    // （空->空 的注册不触发；pump 仅在确有接受时调用本函数）。
    m_aggregate.m_revision++;
    m_aggregate.m_items = std::move(items);
}

void CLFActivityHub::unregisterSource(SourceId id) {
    std::lock_guard<std::mutex> lk(m_mutex);
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (it->m_id == id) {
            m_entries.erase(it);
            rebuildLocked();
            m_dirty.store(true);
            return;
        }
    }
}

void CLFActivityHub::clearSources() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_entries.clear();
    rebuildLocked();
    m_dirty.store(true);
}

std::size_t CLFActivityHub::sourceCount() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_entries.size();
}

bool CLFActivityHub::pump() {
    // UI 泵线程唯一调用；先把 dirty 消费掉（若拉取期间 provider 再 notify 会重新置位）。
    (void)m_dirty.exchange(false);

    // 在锁外取各 source current()（只取共享指针；provider current() 为 atomic_load）。
    std::vector<std::pair<SourceId, std::shared_ptr<ICLFActivitySource>>> sources;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        sources.reserve(m_entries.size());
        for (const auto& e : m_entries) sources.emplace_back(e.m_id, e.m_source);
    }

    std::vector<std::pair<SourceId, std::shared_ptr<const CLFActivitySnapshot>>> fetched;
    fetched.reserve(sources.size());
    for (auto& [id, src] : sources) {
        if (!src) continue;
        try {
            auto snap = src->current();
            if (snap) fetched.emplace_back(id, std::move(snap));
        } catch (...) {
            // provider current() 异常不得击穿 UI 泵；该源本轮跳过。
        }
    }

    bool anyAccepted = false;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (const auto& [id, snap] : fetched) {
            if (!snap) continue;
            // 查找仍注册的同一个 source（pump 期间可能被 unregister）。
            Entry* target = nullptr;
            for (auto& e : m_entries) {
                if (e.m_id == id) { target = &e; break; }
            }
            if (!target) continue;
            if (!accepts(*target, *snap)) continue;
            target->m_hasAccepted = true;
            target->m_lastEpoch = snap->m_epoch;
            target->m_lastRevision = snap->m_revision;
            target->m_accepted = *snap;   // 深拷贝小快照（≤50 active）
            anyAccepted = true;
        }
        if (anyAccepted) rebuildLocked();
    }
    return anyAccepted;
}

CLFActivityAggregate CLFActivityHub::aggregate() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_aggregate;
}

std::vector<CLFActivityItem> CLFActivityHub::currentItems() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_aggregate.m_items;
}

std::size_t CLFActivityHub::activeCount() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_aggregate.m_items.size();
}

std::size_t CLFActivityHub::activeCount(CLFActivityKind kind) const {
    std::lock_guard<std::mutex> lk(m_mutex);
    std::size_t n = 0;
    for (const auto& item : m_aggregate.m_items) {
        if (item.m_kind == kind) ++n;
    }
    return n;
}

void CLFActivityHub::notifyChanged(SourceId id) {
    (void)id;   // dirty 合并；pump 总是拉取全部已注册 source（ID 只为调用方语义）
    m_dirty.store(true);
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(m_notifierMutex);
        cb = m_notifier;   // 拷贝后锁外调用（回调可重入 notify/setDirtyNotifier）
    }
    if (cb) {
        try { cb(); } catch (...) { /* 不重入死锁/不击穿 provider */ }
    }
}

bool CLFActivityHub::consumeDirty() {
    return m_dirty.exchange(false);
}

bool CLFActivityHub::isDirty() const {
    return m_dirty.load();
}

void CLFActivityHub::setDirtyNotifier(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(m_notifierMutex);
    m_notifier = std::move(cb);
}

void CLFActivityHub::clearDirtyNotifier() {
    std::lock_guard<std::mutex> lk(m_notifierMutex);
    m_notifier = nullptr;
}

} // namespace CLF::CLFView
