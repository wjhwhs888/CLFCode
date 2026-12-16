// qa_CLFActivityHub.cpp — V2a 只读 Activity 合同 / Hub 聚合 / dirty 唤醒（设计 §13.5）
// 覆盖 UI-ACT-01..05 的纯合同/Hub 层（非真实 subagent/后台 source 集成）。

#include <boost/ut.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "CLFTypes/CLFActivity.hpp"
#include "CLFView/CLFActivityHub.hpp"

using namespace boost::ut;
using CLF::CLFTypes::CLFActivityItem;
using CLF::CLFTypes::CLFActivityKind;
using CLF::CLFTypes::CLFActivityProgress;
using CLF::CLFTypes::CLFActivitySnapshot;
using CLF::CLFTypes::CLFActivityStatus;
using CLF::CLFTypes::CLFActivityPhase;
using CLF::CLFTypes::ICLFActivitySource;
using CLF::CLFView::CLFActivityHub;

namespace {

class FakeSource : public ICLFActivitySource {
public:
    std::shared_ptr<const CLFActivitySnapshot> current() const override {
        return m_published.load();
    }
    void publish(std::shared_ptr<const CLFActivitySnapshot> snap) {
        m_published.store(std::move(snap));
    }
private:
    mutable std::atomic<std::shared_ptr<const CLFActivitySnapshot>> m_published;
};

CLFActivityItem item(const std::string& id, CLFActivityKind kind,
                     CLFActivityStatus status = CLFActivityStatus::Running,
                     long long startedAtMs = 1000) {
    CLFActivityItem it;
    it.m_id = id;
    it.m_kind = kind;
    it.m_name = "task-" + id;
    it.m_status = status;
    it.m_startedAtMs = startedAtMs;
    return it;
}

std::shared_ptr<const CLFActivitySnapshot> snap(
    std::uint64_t epoch, std::uint64_t rev, std::vector<CLFActivityItem> items = {}) {
    auto s = std::make_shared<CLFActivitySnapshot>();
    s->m_epoch = epoch;
    s->m_revision = rev;
    s->m_items = std::move(items);
    return s;
}

} // anonymous namespace

const boost::ut::suite<"CLFActivityHub"> tests = [] {
    "合同基础：active-only 状态枚举/phase 闭合枚举/未知缺省值不造数"_test = [] {
        expect(static_cast<int>(CLFActivityKind::Subagent) == 0);
        expect(static_cast<int>(CLFActivityKind::BackgroundJob) == 1);
        expect(static_cast<int>(CLFActivityStatus::Queued) == 0);
        expect(static_cast<int>(CLFActivityStatus::Running) == 1);
        expect(static_cast<int>(CLFActivityStatus::Finishing) == 2);
        expect(static_cast<int>(CLFActivityPhase::Unknown) == 0);
        expect(static_cast<int>(CLFActivityPhase::Finalizing) == 4);
        CLFActivityItem it;
        expect(it.m_status == CLFActivityStatus::Running);
        expect(it.m_startedAtMs == -1);
        expect(!it.m_progress.has_value());
        CLFActivityProgress pr;
        expect(pr.m_phase == CLFActivityPhase::Unknown);
        expect(pr.m_iteration == -1);
        expect(pr.m_completedSteps == -1 && pr.m_totalSteps == -1);
        expect(pr.m_tokens == -1);
        expect(pr.m_lastActivityAtMs == -1);
        CLFActivitySnapshot s;
        expect(s.m_epoch == 0_u64 && s.m_revision == 0_u64 && s.m_items.empty());
    };

    "UI-ACT-01：首次接受；同 epoch 严格更大 revision 接受；同/旧 revision 迟到丢弃；每 source 独立"_test = [] {
        CLFActivityHub hub;
        auto a = std::make_shared<FakeSource>();
        auto b = std::make_shared<FakeSource>();
        const auto idA = hub.registerSource(a);
        const auto idB = hub.registerSource(b);
        expect(idA != 0_u64 && idB != 0_u64 && idA != idB);
        expect(hub.registerSource(nullptr) == 0_u64);
        expect(hub.sourceCount() == 2_ul);

        a->publish(snap(1, 0, {item("a0", CLFActivityKind::Subagent)}));
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        const auto rev1 = hub.aggregate().m_revision;

        a->publish(snap(1, 3, {item("a1", CLFActivityKind::Subagent), item("a2", CLFActivityKind::BackgroundJob)}));
        expect(hub.pump());
        expect(hub.activeCount() == 2_ul);
        expect(hub.activeCount(CLFActivityKind::Subagent) == 1_ul);
        expect(hub.activeCount(CLFActivityKind::BackgroundJob) == 1_ul);
        const auto rev2 = hub.aggregate().m_revision;
        expect(rev2 > rev1);

        // 旧 rev2 迟到、同 rev3 晚到：均忽略，不覆盖，不推进聚合 revision
        a->publish(snap(1, 2, {item("stale", CLFActivityKind::Subagent)}));
        expect(!hub.pump());
        a->publish(snap(1, 3, {item("dup", CLFActivityKind::Subagent)}));
        expect(!hub.pump());
        expect(hub.activeCount() == 2_ul);
        expect(hub.aggregate().m_revision == rev2);
        expect(hub.currentItems()[0].m_id == std::string("a1"));

        // 每 source 独立：B 的 rev0 与 A rev3 互不影响（B 首次 rev0 也接受）
        b->publish(snap(1, 0, {item("b0", CLFActivityKind::BackgroundJob)}));
        expect(hub.pump());
        expect(hub.activeCount() == 3_ul);
        expect(hub.activeCount(CLFActivityKind::BackgroundJob) == 2_ul);
        expect(hub.sourceCount() == 2_ul);
    };

    "UI-ACT-02：新 epoch 无条件全量替换（含空 rev0）并清旧项；旧 epoch 高 revision 晚到不复活"_test = [] {
        CLFActivityHub hub;
        auto src = std::make_shared<FakeSource>();
        const auto id = hub.registerSource(src);
        expect(id != 0_u64);
        src->publish(snap(1, 5, {item("old1", CLFActivityKind::Subagent), item("old2", CLFActivityKind::Subagent)}));
        expect(hub.pump());
        expect(hub.activeCount() == 2_ul);

        // Manager reset：新 epoch 2 rev0 空快照 → 全量替换清旧项
        src->publish(snap(2, 0, {}));
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
        expect(hub.currentItems().empty());

        // 同新 epoch rev1 新项
        src->publish(snap(2, 1, {item("new1", CLFActivityKind::Subagent)}));
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(hub.currentItems()[0].m_id == std::string("new1"));
        const auto revAfter = hub.aggregate().m_revision;

        // 旧 epoch 高 revision 晚到：永不覆盖
        src->publish(snap(1, 999, {item("ghost", CLFActivityKind::Subagent)}));
        expect(!hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(hub.currentItems()[0].m_id == std::string("new1"));
        // 同 epoch 旧 revision 不复活
        src->publish(snap(2, 0, {item("oldEpoch2rev0", CLFActivityKind::Subagent)}));
        expect(!hub.pump());
        expect(hub.currentItems()[0].m_id == std::string("new1"));
        expect(hub.aggregate().m_revision == revAfter);
    };

    "UI-ACT-03：两 source 交错各自独立计数；unregister 只清该项并置 dirty，不伤其他源；同 id 不跨源冲突"_test = [] {
        CLFActivityHub hub;
        auto a = std::make_shared<FakeSource>();
        auto b = std::make_shared<FakeSource>();
        const auto idA = hub.registerSource(a);
        const auto idB = hub.registerSource(b);
        // 两个 source 可用同一个业务 id，Hub 按 source 内部隔离（不以 kind/id 当注册身份）
        a->publish(snap(1, 1, {item("same", CLFActivityKind::Subagent), item("a-only", CLFActivityKind::Subagent)}));
        b->publish(snap(1, 1, {item("same", CLFActivityKind::BackgroundJob)}));
        expect(hub.pump());
        expect(hub.activeCount() == 3_ul);
        expect(hub.activeCount(CLFActivityKind::Subagent) == 2_ul);
        expect(hub.activeCount(CLFActivityKind::BackgroundJob) == 1_ul);
        const auto revBefore = hub.aggregate().m_revision;
        (void)hub.consumeDirty();
        expect(!hub.isDirty());

        hub.unregisterSource(idB);
        expect(hub.sourceCount() == 1_ul);
        expect(hub.activeCount() == 2_ul);
        expect(hub.activeCount(CLFActivityKind::BackgroundJob) == 0_ul);
        expect(hub.activeCount(CLFActivityKind::Subagent) == 2_ul);
        expect(hub.aggregate().m_revision == revBefore + 1u);
        expect(hub.isDirty());
        expect(hub.consumeDirty());
        expect(!hub.consumeDirty());

        // 再 pump 不会复活 B；A 的后续新快照正常接受
        expect(!hub.pump());
        expect(hub.activeCount() == 2_ul);
        a->publish(snap(1, 2, {item("a-new", CLFActivityKind::Subagent)}));
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(hub.currentItems()[0].m_id == std::string("a-new"));
        hub.unregisterSource(idA);
        expect(hub.activeCount() == 0_ul);
        hub.unregisterSource(idA);   // 重复注销 no-op
        expect(hub.activeCount() == 0_ul);
    };

    "UI-ACT-04：atomic shared_ptr 快照不可变/旧指针仍有效；并发发布+pump 终态一致不回退"_test = [] {
        auto src = std::make_shared<FakeSource>();
        auto oldSnap = snap(1, 1, {item("old", CLFActivityKind::Subagent)});
        src->publish(oldSnap);
        auto readOld = src->current();
        expect(readOld.get() == oldSnap.get());
        src->publish(snap(1, 2, {item("new", CLFActivityKind::Subagent)}));
        // 旧共享指针内容不被后续发布改写
        expect(readOld->m_revision == 1_u64);
        expect(readOld->m_items.size() == 1_ul && readOld->m_items[0].m_id == std::string("old"));

        CLFActivityHub hub;
        hub.registerSource(src);
        expect(hub.pump());
        expect(hub.currentItems()[0].m_id == std::string("new"));

        // 并发发布（递增 revision/items 数）与 UI 泵交替：接受只前进，旧指针不覆盖新状态。
        CLFActivityHub ch;
        auto cs = std::make_shared<FakeSource>();
        ch.registerSource(cs);
        cs->publish(snap(7, 0, {}));
        expect(ch.pump());
        std::atomic<bool> stop{false};
        std::thread writer([&] {
            for (int i = 1; i <= 300; ++i) {
                auto s = std::make_shared<CLFActivitySnapshot>();
                s->m_epoch = 7;
                s->m_revision = static_cast<std::uint64_t>(i);
                const int n = i % 4;
                for (int k = 0; k < n; ++k) {
                    s->m_items.push_back(item("w" + std::to_string(k), CLFActivityKind::BackgroundJob));
                }
                s->m_items.push_back(item("rev-" + std::to_string(i), CLFActivityKind::Subagent));
                cs->publish(std::move(s));
            }
            stop.store(true);
        });
        std::uint64_t lastSeenRevision = 0;
        int pumps = 0;
        while (!stop.load() || pumps < 400) {
            ch.pump();
            const auto agg = ch.aggregate();
            bool foundMarker = false;
            for (const auto& it : agg.m_items) {
                if (it.m_kind == CLFActivityKind::Subagent) {
                    expect(it.m_id.rfind("rev-", 0) == 0);
                    const auto rev = static_cast<std::uint64_t>(std::stoull(it.m_id.substr(4)));
                    expect(rev >= lastSeenRevision);   // 只前进，旧快照绝不覆盖新
                    lastSeenRevision = rev;
                    foundMarker = true;
                }
            }
            (void)foundMarker;
            if (stop.load() && lastSeenRevision == 300) break;
            ++pumps;
        }
        writer.join();
        // 收尾必须收敛到最新发布（终态/最终快照不回退）
        ch.pump();
        const auto finalItems = ch.currentItems();
        int markers = 0;
        std::uint64_t finalRev = 0;
        for (const auto& it : finalItems) {
            if (it.m_kind == CLFActivityKind::Subagent && it.m_id.rfind("rev-", 0) == 0) {
                ++markers;
                finalRev = static_cast<std::uint64_t>(std::stoull(it.m_id.substr(4)));
            }
        }
        expect(markers == 1);
        expect(finalRev == 300_u64);
        expect(!ch.pump());   // 已是最新，不再接受/变化
    };

    "UI-ACT-05：notifier 锁外可重入/抛异常被吞；dirty 合并不丢终态删除；pump 后计数真实收敛"_test = [] {
        CLFActivityHub hub;
        auto src = std::make_shared<FakeSource>();
        const auto id = hub.registerSource(src);
        std::atomic<int> calls{0};
        std::atomic<bool> reentered{false};
        hub.setDirtyNotifier([&] {
            ++calls;
            if (!reentered.exchange(true)) {
                // 重入 notify + 可重入查询 sourceCount（证明回调期间未持 Hub 内部锁）
                expect(hub.sourceCount() == 1_ul);
                hub.notifyChanged(id);
            }
        });
        src->publish(snap(3, 1, {item("busy", CLFActivityKind::Subagent)}));
        hub.notifyChanged(id);
        expect(calls.load() == 2);   // 外层 + 重入一次，无死锁
        expect(hub.isDirty());
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(!hub.isDirty());

        // 高频 notify 只置位合并；consumeDirty 恰一次 true；不丢最终 dirty
        for (int i = 0; i < 1000; ++i) hub.notifyChanged(id);
        expect(calls.load() == 1002);
        expect(hub.isDirty());
        expect(hub.consumeDirty());
        expect(!hub.isDirty());

        // 回调抛异常必须被吞，不击穿 provider；dirty 仍置位
        bool threw = false;
        hub.setDirtyNotifier([&] { threw = true; throw std::runtime_error("wake failed"); });
        try {
            hub.notifyChanged(id);
        } catch (...) {
            expect(false);   // notifyChanged 不应抛出
        }
        expect(threw);
        expect(hub.isDirty());

        // 源发布终态删除后的快照（rev2 无 busy）→ notify → 下一次 pump 必反映删除
        hub.setDirtyNotifier(nullptr);
        src->publish(snap(3, 2, {}));
        hub.notifyChanged(id);
        expect(hub.activeCount() == 1_ul);   // pump 前聚合仍是上一已发布快照
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
        expect(hub.currentItems().empty());
        // 没有新快照时重复 pump 不改状态/dirty
        expect(!hub.pump());
        expect(hub.activeCount() == 0_ul);

        hub.clearSources();
        expect(hub.sourceCount() == 0_ul);
        expect(hub.activeCount() == 0_ul);
    };
};

int main() {}
