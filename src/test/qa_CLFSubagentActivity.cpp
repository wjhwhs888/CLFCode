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
using CLF::CLFTypes::CLFActivityPhase;
using CLF::CLFTypes::CLFActivityProgress;
using CLF::CLFTypes::CLFAgentProgressUpdate;
using CLF::CLFTypes::ICLFAgentProgressObserver;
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

// 已批准只读 observer 的 fake child：接到 Manager 安装的 observer 后，在 run 的
// 自有线程按检查点同步上报；随后阻塞等待测试读快照（不触网/不改真实 child）。
class ProgressChild final : public ICLFSubagentChild {
public:
    ProgressChild(std::atomic<bool>& release, std::atomic<bool>& started)
        : m_release(release), m_started(started) {}
    void setProgressObserver(ICLFAgentProgressObserver* observer) noexcept override {
        m_observer.store(observer);
    }
    CLFTurnOutcome run() override {
        auto* obs = m_observer.load();
        if (obs) {
            CLFAgentProgressUpdate u;
            u.m_progress.m_phase = CLFActivityPhase::Starting;
            u.m_progress.m_currentStep = "SHOULD_BE_CLEARED";   // 非 ExecutingTool 清空
            u.m_progress.m_iteration = 0;                       // 非1-based非法→未知
            u.m_progress.m_tokens = 999;                        // 运行中始终忽略→-1
            u.m_progress.m_lastActivityAtMs = 100;
            obs->onAgentProgress(u);
            CLFAgentProgressUpdate e;
            e.m_progress.m_phase = CLFActivityPhase::ExecutingTool;
            e.m_progress.m_currentStep = "read_file; \x1B[参数秘密";  // 只留ASCII白名单短名
            e.m_progress.m_iteration = 2;
            e.m_progress.m_completedSteps = 1;
            e.m_progress.m_totalSteps = 3;
            e.m_progress.m_tokens = 999;
            e.m_progress.m_lastActivityAtMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
            obs->onAgentProgress(e);
        }
        m_started.store(true);
        while (!m_release.load()) std::this_thread::sleep_for(1ms);
        CLFTurnOutcome o;
        o.m_status = CLFTurnOutcome::Status::Completed;
        o.m_text = "progress-done";
        o.m_inputCommitted = true;
        return o;
    }
    void requestInterrupt() override {}
    long long totalTokens() const override { return 5; }
private:
    std::atomic<ICLFAgentProgressObserver*> m_observer{nullptr};
    std::atomic<bool>& m_release;
    std::atomic<bool>& m_started;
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
        // 类型化 tap：取消终态也入 UI 通知队列（不等既有 completion 消费/autoWake）；
        // 既有 takeCompletions 对 Cancelled 的旧语义不改。
        auto cancelTyped = mgr1.drainSubagentNotices();
        expect(cancelTyped.size() == 1_ul);
        if (!cancelTyped.empty()) {
            expect(cancelTyped[0].m_completion.m_info.m_taskId == id);
            expect(cancelTyped[0].m_completion.m_info.m_status == CLF::CLFCore::CLFSubagentStatus::Cancelled);
            expect(cancelTyped[0].m_completion.m_cancelSource == std::string("test-kill"));
        }
        expect(!mgr1.hasPendingSubagentNotices());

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

    "已批准只读进度 observer：fake child 真实回调→Task sink→Manager 快照 progress→Hub→Panel/format；终态清空"_test = [] {
        std::atomic<bool> release{false}, started{false};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            return std::make_unique<ProgressChild>(release, started);
        });
        CLFActivityHub hub;
        const auto srcId = hub.registerSource(aliasOf(mgr));
        std::atomic<int> notes{0};
        mgr.setActivityChangedNotifier([&] { ++notes; hub.notifyChanged(srcId); });
        expect(hub.pump());   // 初始空
        std::string id, err;
        expect(mgr.launch("progress-check", "check real observer plumbing", "t-progress", id, err));
        expect(waitUntil([&] { return started.load(); }));
        auto snap = mgr.current();
        expect(snap != nullptr);
        if (!snap || snap->m_items.empty()) return;
        expect(snap->m_items.size() == 1_ul);
        const auto& it = snap->m_items[0];
        expect(it.m_id == id);
        expect(it.m_id != std::string("t-progress"));
        expect(it.m_progress.has_value());
        if (!it.m_progress) return;
        const auto& p = *it.m_progress;
        expect(p.m_phase == CLFActivityPhase::ExecutingTool);
        expect(p.m_currentStep == std::string("read_file"));   // 非白名单字符被丢弃
        expect(p.m_iteration == 2);
        expect(p.m_completedSteps == 1 && p.m_totalSteps == 3);
        expect(p.m_tokens == -1);                              // 运行中不暴露 fake 999
        expect(p.m_lastActivityAtMs > 0 && p.m_lastActivityAtMs < it.m_startedAtMs + 5000);
        expect(notes.load() >= 2);                             // Starting + Executing 发布锁外notifier
        expect(hub.isDirty());
        expect(hub.pump());
        expect(hub.activeCount(CLFActivityKind::Subagent) == 1_ul);
        expect(hub.currentItems()[0].m_progress.has_value());
        const std::string line = CLF::CLFView::formatActivityLine(
            hub.currentItems()[0], it.m_startedAtMs + 1500);
        expect(line.find("运行中 · 1s") != std::string::npos);
        expect(line.find("执行工具 read_file") != std::string::npos);
        expect(line.find("第 2 轮") != std::string::npos);
        expect(line.find("1/3 步") != std::string::npos);
        expect(line.find("tok") == std::string::npos);         // tokens=-1省略
        // 最近活动 age 用同一单调时钟：相对 lastActivity 后1.5s 计算（独立于调度墙钟）。
        const std::string ageLine = CLF::CLFView::formatActivityLine(
            hub.currentItems()[0], p.m_lastActivityAtMs + 1500);
        expect(ageLine.find("最近活动 1s 前") != std::string::npos);
        expect(line.find('\x1B') == std::string::npos && line.find("秘密") == std::string::npos);
        const auto panel = CLF::CLFView::buildActivityPanel(hub.currentItems(), it.m_startedAtMs + 1500);
        expect(panel.m_lines.size() == 1_ul && panel.m_lines[0].find("执行工具 read_file") != std::string::npos);
        expect(panel.m_lines[0].find("1/3 步") != std::string::npos);

        release.store(true);
        expect(waitUntil([&] { auto s = mgr.current(); return s && s->m_items.empty(); }));
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
        expect(hub.currentItems().empty());
        expect(mgr.takeCompletions().size() == 1_ul);          // 既有完成路径不变
    };

    "已批准 typed通知tap：终态入独立queue不受autoWake影响；drain搬空不改既有takeCompletions/重通知仍可读"_test = [] {
        std::atomic<bool> release{false}, started{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            return std::make_unique<BlockingChild>(release, started, interrupts);
        });
        mgr.setAutoWake(false);
        expect(!mgr.hasPendingSubagentNotices());
        std::string id, err;
        expect(mgr.launch("typed-review", "check typed tap", "t-tap", id, err));
        expect(waitUntil([&] { return started.load(); }));
        release.store(true);
        expect(waitUntil([&] { auto s = mgr.current(); return s && s->m_items.empty(); }));
        expect(mgr.hasPendingSubagentNotices());
        auto records = mgr.drainSubagentNotices();
        expect(records.size() == 1_ul);
        if (records.size() != 1_ul) return;
        const auto& rec = records[0];
        expect(rec.m_sequence >= 1_u64);
        expect(rec.m_completion.m_info.m_taskId == id);
        expect(rec.m_completion.m_info.m_name == std::string("typed-review"));
        expect(rec.m_completion.m_info.m_status == CLF::CLFCore::CLFSubagentStatus::Completed);
        expect(rec.m_completion.m_text == std::string("activity-done"));
        expect(rec.m_completion.m_info.m_tokens == 7);
        expect(rec.m_completion.m_durationMs >= 0);
        expect(!mgr.hasPendingSubagentNotices());
        expect(mgr.drainSubagentNotices().empty());            // drain后不重复通知
        auto existing = mgr.takeCompletions();                 // 独立：既有父通知/唤醒消费路径仍拿到同一条
        expect(existing.size() == 1_ul);
        if (!existing.empty()) {
            expect(existing[0].m_info.m_taskId == id);
            expect(existing[0].m_text == std::string("activity-done"));
        }
    };
};

int main() {}
