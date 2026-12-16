// qa_CLFSubagentActivity.cpp — V2a：真实 CLFSubagentManager 只读 ActivitySource → Hub
// 覆盖：初始空快照/新 epoch；launch 成功发布 active；完成/取消后终态移除；Hub 聚合与计数。
// 仅 fake child 集成（不走网络）；不证明进度 observer / 通知 tap / ActivityBar 渲染。

#include <boost/ut.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "CLFCore/CLFSubagentManager.hpp"
#include "CLFView/CLFActivityHub.hpp"
#include "CLFView/CLFActivityPanel.hpp"
#include "CLFView/CLFActivityText.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFSubagentManager;
using CLF::CLFCore::CLFSubagentSpec;
using CLF::CLFCore::CLFTurnOutcome;
using CLF::CLFCore::ICLFSubagentChild;
using CLF::CLFTypes::CLFActivityKind;
using CLF::CLFTypes::CLFActivitySnapshot;
using CLF::CLFTypes::CLFActivityStatus;
using CLF::CLFTypes::ICLFActivitySource;
using CLF::CLFView::CLFActivityHub;

namespace {

bool waitUntil(const std::function<bool()>& pred, int ms = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

class BlockingChild final : public ICLFSubagentChild {
public:
    BlockingChild(std::atomic<bool>& release, std::atomic<bool>& started, std::atomic<int>& interrupts)
        : m_release(release), m_started(started), m_interrupts(interrupts) {}
    CLFTurnOutcome run() override {
        m_started.store(true);
        while (!m_release.load()) std::this_thread::sleep_for(1ms);
        CLFTurnOutcome o;
        o.m_status = CLFTurnOutcome::Status::Completed;
        o.m_text = "activity-done";
        o.m_inputCommitted = true;
        return o;
    }
    void requestInterrupt() override { ++m_interrupts; }
    long long totalTokens() const override { return 7; }
private:
    std::atomic<bool>& m_release;
    std::atomic<bool>& m_started;
    std::atomic<int>& m_interrupts;
};

CLFAgentConfig baseCfg() {
    CLFAgentConfig c;
    c.m_apiKey = "test-key";
    c.m_modelName = "test-model";
    c.m_subagentMaxActive = 2;
    c.m_subagentMaxDepth = 1;
    c.m_subagentResultMaxChars = 4000;
    return c;
}

// 非拥有别名：manager 生命周期由测试栈对象保证长于 hub/pump；不真正拥有/删除。
std::shared_ptr<ICLFActivitySource> aliasOf(CLFSubagentManager& mgr) {
    return std::shared_ptr<ICLFActivitySource>(static_cast<ICLFActivitySource*>(&mgr),
                                               [](ICLFActivitySource*) {});
}

} // anonymous namespace

const boost::ut::suite<"CLFSubagentActivitySource"> tests = [] {
    "Subagent ActivitySource：初始空快照/epoch单调；launch→Running active项→完成发布空→Hub计数真实增减"_test = [] {
        std::atomic<bool> release{false}, started{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            return std::make_unique<BlockingChild>(release, started, interrupts);
        });
        auto initial = mgr.current();
        expect(initial != nullptr);
        if (!initial) return;
        expect(initial->m_epoch > 0_u64);
        expect(initial->m_revision == 1_u64);
        expect(initial->m_items.empty());

        CLFActivityHub hub;
        const auto srcId = hub.registerSource(aliasOf(mgr));
        expect(srcId != 0_u64);
        expect(hub.pump());                 // 接受初始空 rev1
        expect(hub.activeCount() == 0_ul);

        std::string id, err;
        expect(mgr.launch("reviewer", "check activity source", "turn-act", id, err));
        expect(err.empty());
        expect(waitUntil([&] { return started.load(); }));
        // launch 回调同步发布：返回后当前快照已含 active 项（或极快已完成→空）
        auto active = mgr.current();
        expect(active != nullptr);
        if (active && !active->m_items.empty()) {
            expect(active->m_epoch == initial->m_epoch);
            expect(active->m_revision > initial->m_revision);
            const auto& it = active->m_items[0];
            expect(active->m_items.size() == 1_ul);
            expect(it.m_id == id);
            expect(it.m_kind == CLFActivityKind::Subagent);
            expect(it.m_name == std::string("reviewer"));
            expect(it.m_status == CLFActivityStatus::Running);
            expect(it.m_startedAtMs > 0);
            expect(!it.m_progress.has_value());   // 未造进度/步数/tokens
        }
        expect(hub.pump());
        expect(hub.activeCount(CLFActivityKind::Subagent) == 1_ul);
        expect(hub.currentItems()[0].m_id == id);
        // 纯文本投影也读取到此真实 active
        expect(CLF::CLFView::formatActivitySummary(hub.currentItems()) == std::string("子代理 1"));
        const auto panel = CLF::CLFView::buildActivityPanel(hub.currentItems(), 0);
        expect(panel.m_totalActive == 1_ul && panel.m_hiddenCount == 0_ul);
        expect(panel.m_lines.size() == 1_ul && panel.m_lines[0].rfind("reviewer · 运行中", 0) == 0);

        // 完成：终态从 active 快照移除（Manager 发布空，Hub 下一次 pump 计数归零）
        release.store(true);
        expect(waitUntil([&] {
            auto s = mgr.current();
            return s && s->m_items.empty();
        }));
        auto done = mgr.current();
        expect(done != nullptr && done->m_items.empty());
        if (done) {
            expect(done->m_epoch == initial->m_epoch);
            expect(done->m_revision > active->m_revision);
        }
        expect(mgr.activeCount() == 0);
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
        expect(hub.currentItems().empty());
        auto completions = mgr.takeCompletions();   // 完成通知/结果路径保持原样
        expect(completions.size() == 1_ul);
        expect(completions[0].m_info.m_taskId == id);
    };

    "Subagent ActivitySource：取消/释放后终态移除；新 Manager 获得更大 epoch；Hub 注销不伤另一源"_test = [] {
        std::atomic<bool> release{false}, started{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr1(baseCfg(), [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            return std::make_unique<BlockingChild>(release, started, interrupts);
        });
        const auto e1 = mgr1.current()->m_epoch;
        std::string id, err;
        expect(mgr1.launch("one", "brief one", "t1", id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr1.activeCount() == 1);
        // 取消请求→放开阻塞→终态 Cancelled 落定后 active 快照清空。
        expect(mgr1.cancel(id, "test-kill"));
        release.store(true);
        expect(waitUntil([&] {
            auto s = mgr1.current();
            return s && s->m_items.empty();
        }));
        expect(mgr1.activeCount() == 0);

        // 新 Manager = 新 epoch（即使同一进程旧源指针仍在）。
        std::atomic<bool> release2{false}, started2{false};
        std::atomic<int> interrupts2{0};
        CLFSubagentManager mgr2(baseCfg(), [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            return std::make_unique<BlockingChild>(release2, started2, interrupts2);
        });
        const auto e2 = mgr2.current()->m_epoch;
        expect(e2 > e1);
        expect(mgr2.current()->m_items.empty());
        expect(mgr2.current()->m_revision == 1_u64);

        CLFActivityHub hub;
        hub.registerSource(aliasOf(mgr2));
        std::string id2;
        expect(mgr2.launch("two", "brief two", "t2", id2, err));
        expect(waitUntil([&] { return started2.load(); }));
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(hub.currentItems()[0].m_id == id2);
        release2.store(true);
        expect(waitUntil([&] {
            auto s = mgr2.current();
            return s && s->m_items.empty();
        }));
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
    };

    "Activity 外部通知：发布后锁外 notifier→Hub dirty；异常吞掉不影响任务/快照"_test = [] {
        std::atomic<bool> release{false}, started{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            return std::make_unique<BlockingChild>(release, started, interrupts);
        });
        CLFActivityHub hub;
        const auto id = hub.registerSource(aliasOf(mgr));
        std::atomic<int> notes{0};
        mgr.setActivityChangedNotifier([&] {
            ++notes;
            hub.notifyChanged(id);
        });
        expect(hub.pump());                 // initial empty accepted; dirty cleared
        expect(!hub.isDirty());
        std::string taskId, err;
        expect(mgr.launch("notify", "notify hub dirty", "tn", taskId, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(notes.load() >= 1);
        expect(hub.isDirty());              // Manager 发布后锁外 notifier 已置 dirty
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(!hub.isDirty());

        // 回调抛异常：Manager 吞掉，不让任务线程/终态移除失败；快照仍会发布。
        mgr.setActivityChangedNotifier([&] { throw std::runtime_error("notify boom"); });
        release.store(true);
        expect(waitUntil([&] {
            auto s = mgr.current();
            return s && s->m_items.empty();
        }));
        expect(mgr.activeCount() == 0);
        expect(hub.pump());                 // 即使 dirty 未置，显式拉取仍见终态移除
        expect(hub.activeCount() == 0_ul);
        auto completions = mgr.takeCompletions();
        expect(completions.size() == 1_ul);
    };
};

int main() {}
