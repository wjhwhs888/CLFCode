// CLFActivityHub.hpp — 只读活动源聚合（设计 v1.2 §13.5，clf_view 纯内存层）
//
// 职责：
//   - 管理已注册 ICLFActivitySource（稳定 sourceId，永不复用）；注销立即清该项
//   - 每源记 (lastEpoch,lastRevision)：首次快照接受；新 epoch 无条件全量替换该源
//     （即使 revision 更小/为0）；同 epoch 仅接受严格更大 revision；旧 epoch/旧
//     revision 的迟到指针或回调忽略，绝不复活旧项
//   - pump() 只在 UI 泵线程调用：从每个源 current() 取原子共享指针（无 Manager 锁），
//     应用可接受快照后重建 active 聚合视图
//   - dirty 合并唤醒：notifyChanged() 线程安全置位并在锁外调用 wake 回调（异常吞掉、
//     不持锁、可重入）；TUI 下一帧 dirty.exchange(false)+pump()，终态删除必在下次 pump 可见
//   - 不写会话/模型/JSONL；不本地造终态、不解析通知文本
//
// 尚未接入：subagent Manager source/observer、BackgroundShell source、ActivityBar/
// F2//tasks 渲染（后续 V2/V3 批次）。本类为纯合同/Hub 层。
//
// example:
//   CLFActivityHub hub;
//   auto id = hub.registerSource(src);   // UI/main 线程
//   hub.setDirtyNotifier([&] { terminal.requestRefresh(); }); // 可在任意线程调用
//   hub.notifyChanged(id);               // provider 发布后锁外调用
//   bool changed = hub.pump();           // UI 泵线程
//   auto items = hub.currentItems();     // 只读拷贝（≤仓库视图）

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "CLFTypes/CLFActivity.hpp"

namespace CLF::CLFView {

struct CLFActivityAggregate {
    std::uint64_t m_revision = 0;   // Hub 聚合内容 revision（每次接受新快照/注销变化递增）
    std::vector<CLF::CLFTypes::CLFActivityItem> m_items;  // 按注册顺序 + 各源 items 顺序
};

class CLFActivityHub {
public:
    using SourceId = std::uint64_t;

    CLFActivityHub() = default;
    ~CLFActivityHub() = default;

    CLFActivityHub(const CLFActivityHub&) = delete;
    CLFActivityHub& operator=(const CLFActivityHub&) = delete;

    // —— UI/主线程（非泵线程之外可注册；实现内部 mutex 保护注册表）——
    SourceId registerSource(std::shared_ptr<CLF::CLFTypes::ICLFActivitySource> source);
    void unregisterSource(SourceId id);
    void clearSources();
    std::size_t sourceCount() const;

    // —— UI 泵线程：拉取所有 source 的 current() 快照并应用接受规则 ——
    // 返回 true 表示有 source 快照被接受或注册项被移除，聚合视图可能变化。
    bool pump();

    // 当前聚合视图快照（线程安全拷贝；UI 只读）。
    CLFActivityAggregate aggregate() const;
    std::vector<CLF::CLFTypes::CLFActivityItem> currentItems() const;
    std::size_t activeCount() const;
    std::size_t activeCount(CLF::CLFTypes::CLFActivityKind kind) const;

    // —— dirty / 唤醒（任意线程，尤其 provider 发布快照后锁外调用；高频可合并）——
    void notifyChanged(SourceId id = 0);
    bool consumeDirty();   // exchange(false)
    bool isDirty() const;
    // 唤醒回调只做线程安全投递（如 PostEvent/原子置位）；Hub 不持锁调用并吞异常。
    void setDirtyNotifier(std::function<void()> cb);
    void clearDirtyNotifier();

private:
    struct Entry {
        SourceId m_id = 0;
        std::shared_ptr<CLF::CLFTypes::ICLFActivitySource> m_source;
        bool m_hasAccepted = false;
        std::uint64_t m_lastEpoch = 0;
        std::uint64_t m_lastRevision = 0;
        CLF::CLFTypes::CLFActivitySnapshot m_accepted;   // 最近接受的快照（items 可能旧）
    };

    static bool accepts(const Entry& e, const CLF::CLFTypes::CLFActivitySnapshot& snap);
    void rebuildLocked();

    mutable std::mutex m_mutex;
    std::vector<Entry> m_entries;   // 稳定注册顺序
    SourceId m_nextSourceId = 1;
    CLFActivityAggregate m_aggregate;
    std::atomic<bool> m_dirty{false};

    mutable std::mutex m_notifierMutex;
    std::function<void()> m_notifier;
};

} // namespace CLF::CLFView
