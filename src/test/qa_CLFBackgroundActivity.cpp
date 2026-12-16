// qa_CLFBackgroundActivity.cpp — V2a：真实 BackgroundShellManager ActivitySource → Hub
// fake runner 阻塞/取消；覆盖初始空、launch active(BackgroundJob)、完成/取消终态移除、
// 外部 notifier→Hub dirty、新 Manager 新 epoch。不启动真实进程，不证明 ActivityBar。

#include <boost/ut.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFView/CLFActivityHub.hpp"
#include "CLFView/CLFActivityPanel.hpp"
#include "CLFView/CLFActivityText.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFBackgroundShellManager;
using CLF::CLFCore::CLFBackgroundShellOptions;
using CLF::CLFCore::CLFExecResult;
using CLF::CLFCore::CLFExecSpec;
using CLF::CLFTypes::CLFActivityKind;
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

CLFBackgroundShellOptions opts() {
    CLFBackgroundShellOptions o;
    o.m_maxActive = 2;
    return o;
}

std::shared_ptr<ICLFActivitySource> aliasOf(CLFBackgroundShellManager& mgr) {
    return std::shared_ptr<ICLFActivitySource>(static_cast<ICLFActivitySource*>(&mgr),
                                               [](ICLFActivitySource*) {});
}

} // anonymous namespace

const boost::ut::suite<"CLFBackgroundActivitySource"> tests = [] {
    "Background ActivitySource：初始空/epoch；launch→BackgroundJob Running项→Hub计数；完成移除後takeCompletions原样"_test = [] {
        CLFBackgroundShellOptions o = opts();
        std::atomic<bool> release{false}, started{false};
        std::atomic<int> cancelledPolls{0};
        CLFBackgroundShellManager mgr(o, [&](const CLFExecSpec&, const std::function<bool()>& isCancelled) {
            started.store(true);
            while (!release.load()) {
                if (isCancelled && isCancelled()) {
                    ++cancelledPolls;
                    CLFExecResult r;
                    r.m_interrupted = true;
                    r.m_exitCode = -1;
                    return r;
                }
                std::this_thread::sleep_for(1ms);
            }
            CLFExecResult r;
            r.m_exitCode = 0;
            r.m_stdout = "bg-done\n";
            return r;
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
        std::atomic<int> notes{0};
        mgr.setActivityChangedNotifier([&] { ++notes; hub.notifyChanged(srcId); });
        expect(hub.pump());
        expect(!hub.isDirty());

        std::string id, err;
        expect(mgr.launch("echo tasks", "", id, err));
        expect(err.empty());
        expect(waitUntil([&] { return started.load(); }));
        expect(notes.load() >= 1);
        expect(hub.isDirty());   // 发布后外部 notifier 已置 dirty
        auto active = mgr.current();
        expect(active != nullptr);
        if (active && !active->m_items.empty()) {
            expect(active->m_epoch == initial->m_epoch);
            expect(active->m_revision > initial->m_revision);
            const auto& it = active->m_items[0];
            expect(active->m_items.size() == 1_ul);
            expect(it.m_id == id);
            expect(it.m_kind == CLFActivityKind::BackgroundJob);
            expect(it.m_name == CLF::CLFCore::makeBackgroundJobLabel("echo tasks"));
            expect(it.m_status == CLFActivityStatus::Running);
            expect(it.m_startedAtMs > 0);
            expect(!it.m_progress.has_value());
        }
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(hub.activeCount(CLFActivityKind::BackgroundJob) == 1_ul);
        expect(hub.activeCount(CLFActivityKind::Subagent) == 0_ul);
        expect(hub.currentItems()[0].m_id == id);
        expect(CLF::CLFView::formatActivitySummary(hub.currentItems()) == std::string("后台任务 1"));
        const auto panel = CLF::CLFView::buildActivityPanel(hub.currentItems(), 0);
        expect(panel.m_totalActive == 1_ul);
        const std::string label = CLF::CLFCore::makeBackgroundJobLabel("echo tasks");
        expect(!panel.m_lines.empty() && panel.m_lines[0].rfind(label + " · 运行中", 0) == 0);

        // 完成：runner exit0→AsyncTaskManager 终态→Manager 发布空→Hub pump 计数0
        release.store(true);
        expect(waitUntil([&] {
            auto s = mgr.current();
            return s && s->m_items.empty();
        }));
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
        expect(hub.currentItems().empty());
        auto completions = mgr.takeCompletions();
        expect(completions.size() == 1_ul);
        if (completions.size() == 1_ul) {
            expect(completions[0].m_info.m_taskId == id);
            expect(completions[0].m_result != nullptr);
        }
        expect(cancelledPolls.load() == 0);
        mgr.setActivityChangedNotifier(nullptr);
    };

    "Background ActivitySource：取消→终态移除；新 Manager epoch更大；回调抛异常吞掉仍清active"_test = [] {
        std::atomic<bool> release{false}, started{false};
        std::atomic<int> cancelledPolls{0};
        CLFBackgroundShellManager mgr1(opts(), [&](const CLFExecSpec&, const std::function<bool()>& isCancelled) {
            started.store(true);
            while (!release.load()) {
                if (isCancelled && isCancelled()) {
                    ++cancelledPolls;
                    CLFExecResult r;
                    r.m_interrupted = true;
                    return r;
                }
                std::this_thread::sleep_for(1ms);
            }
            CLFExecResult r; r.m_exitCode = 0; return r;
        });
        const auto e1 = mgr1.current()->m_epoch;
        std::string id, err;
        expect(mgr1.launch("echo cancel-me", "", id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr1.activeCount() == 1);
        mgr1.setActivityChangedNotifier([] { throw std::runtime_error("bg notify boom"); });
        expect(mgr1.cancel(id, "test-kill"));
        // fake runner 不因取消自动脱离阻塞，放开后由 cancelRequested 路径落 Cancelled。
        release.store(true);
        expect(waitUntil([&] {
            auto s = mgr1.current();
            return s && s->m_items.empty();
        }));
        expect(mgr1.activeCount() == 0);

        std::atomic<bool> release2{false}, started2{false};
        std::atomic<int> cancel2{0};
        CLFBackgroundShellManager mgr2(opts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
            started2.store(true);
            while (!release2.load()) std::this_thread::sleep_for(1ms);
            CLFExecResult r; r.m_exitCode = 0; return r;
        });
        const auto e2 = mgr2.current()->m_epoch;
        expect(e2 > e1);
        expect(mgr2.current()->m_items.empty());
        expect(mgr2.current()->m_revision == 1_u64);

        CLFActivityHub hub;
        hub.registerSource(aliasOf(mgr2));
        std::string id2;
        expect(mgr2.launch("echo second", "", id2, err));
        expect(waitUntil([&] { return started2.load(); }));
        expect(hub.pump());
        expect(hub.activeCount() == 1_ul);
        expect(hub.currentItems()[0].m_kind == CLFActivityKind::BackgroundJob);
        release2.store(true);
        expect(waitUntil([&] {
            auto s = mgr2.current();
            return s && s->m_items.empty();
        }));
        expect(hub.pump());
        expect(hub.activeCount() == 0_ul);
        (void)cancel2;
    };
};

int main() {}
