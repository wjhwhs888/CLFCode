// qa_CLFSubagentManager.cpp — subagent S1 Manager 骨架测试（fake child，不走网络）
// 设计：design/设计-subagent机制与实现.md v3 §3.2/3.3/4.1/§6.2 H1-H14 / §七 S1。

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "CLFCore/CLFSubagentManager.hpp"
#include "CLFCore/CLFLogger.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFSubagentCompletion;
using CLF::CLFCore::CLFSubagentManager;
using CLF::CLFCore::CLFSubagentSpec;
using CLF::CLFCore::CLFSubagentStatus;
using CLF::CLFCore::CLFSubagentTaskInfo;
using CLF::CLFCore::CLFTurnOutcome;
using CLF::CLFCore::ICLFSubagentChild;

namespace {

bool waitUntil(const std::function<bool()>& pred, int ms = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

CLFTurnOutcome outcome(CLFTurnOutcome::Status st, std::string text = "", std::string error = "") {
    CLFTurnOutcome o;
    o.m_status = st;
    o.m_text = std::move(text);
    o.m_error = std::move(error);
    o.m_inputCommitted = true;
    return o;
}

bool subagentIdLike(const std::string& id) {
    if (id.size() != 12) return false;
    if (id.compare(0, 4, "sub-") != 0) return false;
    for (size_t i = 4; i < id.size(); ++i) {
        const char c = id[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

class FakeChild final : public ICLFSubagentChild {
public:
    std::function<CLFTurnOutcome()> m_run;
    std::function<void()> m_interrupt;
    long long m_tokens = 0;

    CLFTurnOutcome run() override {
        if (m_run) return m_run();
        return outcome(CLFTurnOutcome::Status::Completed, "default-answer");
    }
    void requestInterrupt() override {
        if (m_interrupt) m_interrupt();
    }
    long long totalTokens() const override { return m_tokens; }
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

std::unique_ptr<ICLFSubagentChild> makeBlockingChild(std::atomic<bool>& release,
                                                     std::atomic<bool>& started,
                                                     std::atomic<int>& interrupts,
                                                     std::atomic<bool>& runFinished) {
    auto child = std::make_unique<FakeChild>();
    child->m_interrupt = [&] { ++interrupts; };
    child->m_tokens = 12;
    child->m_run = [&] {
        started = true;
        while (!release.load()) std::this_thread::sleep_for(1ms);
        runFinished = true;
        return outcome(CLFTurnOutcome::Status::Completed, "blocked-done");
    };
    return child;
}

} // anonymous namespace

const boost::ut::suite<"CLFSubagentManager"> tests = [] {
    "H1 launch 成功：sub-[0-9a-f]{8}、Running、信息正确；非阻塞回执"_test = [] {
        std::atomic<bool> release{false}, started{false}, runFinished{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) {
            return makeBlockingChild(release, started, interrupts, runFinished);
        });
        std::string id, err;
        expect(mgr.launch("reviewer", "review the code", "turn-1", id, err));
        expect(err.empty());
        expect(subagentIdLike(id));
        expect(mgr.activeCount() == 1);
        expect(waitUntil([&] { return started.load(); }));
        const auto tasks = mgr.listTasks();
        expect(tasks.size() == 1_ul);
        if (tasks.size() == 1_ul) {
            expect(tasks[0].m_taskId == id);
            expect(tasks[0].m_name == std::string("reviewer"));
            expect(tasks[0].m_status == CLFSubagentStatus::Running);
            expect(tasks[0].m_depth == 1);
            expect(tasks[0].m_tokens == 0);
            expect(tasks[0].m_startedAt.time_since_epoch().count() > 0);
        }
        release = true;
        expect(waitUntil([&] { return runFinished.load(); }));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_taskId == id);
            expect(batch[0].m_info.m_status == CLFSubagentStatus::Completed);
            expect(batch[0].m_text == std::string("blocked-done"));
        }
    };

    "H2 并发上限：第 3 个被拒 error 含上限；完成/取消后可再派"_test = [] {
        CLFAgentConfig cfg = baseCfg();
        cfg.m_subagentMaxActive = 2;
        std::atomic<bool> release{false}, started1{false}, started2{false}, finished1{false}, finished2{false};
        std::atomic<int> interrupts{0};
        std::atomic<int> calls{0};
        CLFSubagentManager mgr(cfg, [&](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
            const int n = ++calls;
            if (n == 1) return makeBlockingChild(release, started1, interrupts, finished1);
            if (n == 2) return makeBlockingChild(release, started2, interrupts, finished2);
            auto c = std::make_unique<FakeChild>();
            c->m_run = [] { return outcome(CLFTurnOutcome::Status::Completed, "third-ok"); };
            return c;
        });
        std::string id1, id2, id3, err;
        expect(mgr.launch("a", "brief a", "t", id1, err));
        expect(mgr.launch("b", "brief b", "t", id2, err));
        expect(waitUntil([&] { return started1.load() && started2.load(); }));
        expect(!mgr.launch("c", "brief c", "t", id3, err));
        expect(err.find("上限") != std::string::npos);
        expect(err.find("2") != std::string::npos);
        expect(mgr.activeCount() == 2);
        release = true;
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        (void)mgr.takeCompletions();
        std::string id4;
        expect(mgr.launch("c", "brief c", "t", id4, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() >= 1_ul);
    };

    "H3 深度与 spec：maxDepth=1→allowSubagent=false；maxDepth=2→true/depth1；parentDepth=1→depth2/false"_test = [] {
        std::mutex mu;
        std::vector<CLFSubagentSpec> specs;
        auto cfg1 = baseCfg(); cfg1.m_subagentMaxDepth = 1;
        std::atomic<bool> gate1{false};
        CLFSubagentManager m1(cfg1, [&](const CLFSubagentSpec& s) {
            { std::lock_guard<std::mutex> lk(mu); specs.push_back(s); }
            auto c = std::make_unique<FakeChild>();
            c->m_run = [&gate1] { while (!gate1.load()) std::this_thread::sleep_for(1ms); return outcome(CLFTurnOutcome::Status::Completed, "ok"); };
            return c;
        });
        std::string id, err;
        expect(m1.launch("d1", "brief", "t", id, err));
        expect(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return !specs.empty(); }));
        {
            std::lock_guard<std::mutex> lk(mu);
            expect(specs[0].m_depth == 1);
            expect(!specs[0].m_allowSubagent);
        }
        gate1 = true;
        expect(waitUntil([&] { return m1.activeCount() == 0; }));
        (void)m1.takeCompletions();

        auto cfg2 = baseCfg(); cfg2.m_subagentMaxDepth = 2;
        std::atomic<bool> gate2{false};
        CLFSubagentManager m2(cfg2, [&](const CLFSubagentSpec& s) {
            { std::lock_guard<std::mutex> lk(mu); specs.push_back(s); }
            auto c = std::make_unique<FakeChild>();
            c->m_run = [&gate2] { while (!gate2.load()) std::this_thread::sleep_for(1ms); return outcome(CLFTurnOutcome::Status::Completed, "ok"); };
            return c;
        });
        expect(m2.launch("d1", "brief", "t", id, err));
        expect(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return specs.size() == 2_ul; }));
        {
            std::lock_guard<std::mutex> lk(mu);
            expect(specs[1].m_depth == 1);
            expect(specs[1].m_allowSubagent);
        }
        // parentDepth=1：maxDepth=2 可派 depth2 且 allow=false
        m2.setParentDepth(1);
        std::string id2;
        expect(m2.launch("d2", "brief", "t", id2, err));
        expect(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return specs.size() == 3_ul; }));
        {
            std::lock_guard<std::mutex> lk(mu);
            expect(specs[2].m_depth == 2);
            expect(!specs[2].m_allowSubagent);
        }
        gate2 = true;
        expect(waitUntil([&] { return m2.activeCount() == 0; }));
        (void)m2.takeCompletions();

        CLFAgentConfig mc = baseCfg(); mc.m_subagentMaxDepth = 1;
        CLFSubagentManager m3(mc, [&](const CLFSubagentSpec&) { return std::make_unique<FakeChild>(); });
        m3.setParentDepth(1);
        std::string id3, err3;
        expect(!m3.launch("d2", "brief", "t", id3, err3));
        expect(err3.find("深度") != std::string::npos);
    };

    "H4 完成：入队 + wakeCallback 恰一次；字段/tokens/duration/totalChildTokens；队列取后为空"_test = [] {
        std::atomic<int> wakeCount{0};
        std::atomic<bool> release{false}, started{false}, finished{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_tokens = 321;
            c->m_run = [&] {
                started = true;
                while (!release.load()) std::this_thread::sleep_for(1ms);
                finished = true;
                return outcome(CLFTurnOutcome::Status::Completed, "final-answer");
            };
            return c;
        });
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::string id, err;
        expect(mgr.launch("reviewer", "brief", "turn-9", id, err));
        expect(waitUntil([&] { return started.load(); }));
        release = true;
        expect(waitUntil([&] { return finished.load(); }));
        expect(waitUntil([&] { return wakeCount.load() == 1; }));
        expect(mgr.activeCount() == 0);
        expect(mgr.hasPendingWork());
        expect(mgr.totalChildTokens() == 321);
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            const auto& c = batch[0];
            expect(c.m_info.m_taskId == id);
            expect(c.m_info.m_name == std::string("reviewer"));
            expect(c.m_info.m_status == CLFSubagentStatus::Completed);
            expect(c.m_info.m_depth == 1);
            expect(c.m_info.m_tokens == 321);
            expect(c.m_text == std::string("final-answer"));
            expect(c.m_diagnostic.empty());
            expect(c.m_durationMs >= 0);
            expect(c.m_cancelSource.empty());
        }
        expect(!mgr.hasPendingWork());
        expect(mgr.takeCompletions().empty());
        expect(wakeCount.load() == 1);
    };

    "H5 取消运行中：cancel 受理、requestInterrupt 恰一次、Cancelled 不入队不 wake、listTasks 空"_test = [] {
        std::atomic<bool> interrupted{false};
        std::atomic<bool> runStarted{false};
        std::atomic<bool> runReturned{false};
        std::atomic<int> wakeCount{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_tokens = 55;
            c->m_interrupt = [&] { interrupted = true; };
            c->m_run = [&] {
                runStarted = true;
                while (!interrupted.load()) std::this_thread::sleep_for(1ms);
                runReturned = true;
                return outcome(CLFTurnOutcome::Status::Interrupted);
            };
            return c;
        });
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::string id, err;
        expect(mgr.launch("cancel-me", "brief", "t", id, err));
        expect(waitUntil([&] { return runStarted.load(); }));
        expect(mgr.cancel(id, "kill"));
        expect(waitUntil([&] { return runReturned.load(); }));
        expect(interrupted.load());
        expect(!mgr.cancel(id, "kill"));   // 已终态/重复取消不受理
        expect(waitUntil([&] { return mgr.totalChildTokens() == 55; }));
        expect(mgr.takeCompletions().empty());
        expect(wakeCount.load() == 0);
        expect(mgr.listTasks().empty());
        expect(mgr.activeCount() == 0);
    };

    "H6 子 agent 抛异常 / factory 抛异常：Failed + diagnostic，入队一次"_test = [] {
        {
            CLFSubagentManager mgr(baseCfg(), [](const CLFSubagentSpec&) {
                auto c = std::make_unique<FakeChild>();
                c->m_run = []() -> CLFTurnOutcome { throw std::runtime_error("child boom"); };
                return c;
            });
            std::string id, err;
            expect(mgr.launch("boom", "brief", "t", id, err));
            expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }));
            auto batch = mgr.takeCompletions();
            expect(batch.size() == 1_ul);
            if (batch.size() == 1_ul) {
                expect(batch[0].m_info.m_status == CLFSubagentStatus::Failed);
                expect(batch[0].m_diagnostic.find("child boom") != std::string::npos);
            }
        }
        {
            CLFSubagentManager mgr(baseCfg(), [](const CLFSubagentSpec&) -> std::unique_ptr<ICLFSubagentChild> {
                throw std::runtime_error("factory boom");
            });
            std::string id, err;
            expect(mgr.launch("boom2", "brief", "t", id, err));
            expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }));
            auto batch = mgr.takeCompletions();
            expect(batch.size() == 1_ul);
            if (batch.size() == 1_ul) {
                expect(batch[0].m_info.m_status == CLFSubagentStatus::Failed);
                expect(batch[0].m_diagnostic.find("factory boom") != std::string::npos);
            }
        }
        {
            CLFSubagentManager mgr(baseCfg(), [](const CLFSubagentSpec&) {
                auto c = std::make_unique<FakeChild>();
                c->m_run = [] { return outcome(CLFTurnOutcome::Status::Error, "", "api failed"); };
                return c;
            });
            std::string id, err;
            expect(mgr.launch("err", "brief", "t", id, err));
            expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }));
            auto batch = mgr.takeCompletions();
            expect(batch.size() == 1_ul);
            if (batch.size() == 1_ul) {
                expect(batch[0].m_info.m_status == CLFSubagentStatus::Failed);
                expect(batch[0].m_diagnostic == std::string("api failed"));
            }
        }
    };

    "H7 空最终文本：Completed 且 m_text 空 → Failed + 「未产生最终回答」"_test = [] {
        CLFSubagentManager mgr(baseCfg(), [](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_tokens = 17;
            c->m_run = [] { return outcome(CLFTurnOutcome::Status::Completed, ""); };
            return c;
        });
        std::string id, err;
        expect(mgr.launch("empty", "brief", "t", id, err));
        expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFSubagentStatus::Failed);
            expect(batch[0].m_text.empty());
            expect(batch[0].m_diagnostic.find("未产生最终回答") != std::string::npos);
            expect(batch[0].m_info.m_tokens == 17);
        }
    };

    "H8 取消后自然完成：CAS 只一条终态；不入队不 wake；tokens 仍缓存"_test = [] {
        std::atomic<bool> release{false}, started{false}, finished{false};
        std::atomic<int> interrupts{0};
        std::atomic<int> wakeCount{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_tokens = 77;
            c->m_interrupt = [&] { ++interrupts; };
            c->m_run = [&] {
                started = true;
                while (!release.load()) std::this_thread::sleep_for(1ms);
                finished = true;
                return outcome(CLFTurnOutcome::Status::Completed, "natural-after-cancel");
            };
            return c;
        });
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::string id, err;
        expect(mgr.launch("race", "brief", "t", id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.cancel(id, "kill"));
        expect(waitUntil([&] { return interrupts.load() == 1; }));
        release = true;
        expect(waitUntil([&] { return finished.load(); }));
        expect(waitUntil([&] { return mgr.totalChildTokens() == 77; }));
        expect(mgr.takeCompletions().empty());
        expect(wakeCount.load() == 0);
        expect(mgr.activeCount() == 0);
    };

    "H9 析构：运行中取消 + join，无死锁；发出一次 interrupt；总耗时<2s"_test = [] {
        std::atomic<bool> started{false};
        std::atomic<bool> interrupted{false};
        std::atomic<bool> threadExited{false};
        auto mgr = std::make_unique<CLFSubagentManager>(baseCfg(), [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_interrupt = [&] { interrupted = true; };
            c->m_run = [&] {
                started = true;
                while (!interrupted.load()) std::this_thread::sleep_for(1ms);
                threadExited = true;
                return outcome(CLFTurnOutcome::Status::Interrupted);
            };
            return c;
        });
        std::string id, err;
        expect(mgr->launch("dtor", "brief", "t", id, err));
        expect(waitUntil([&] { return started.load(); }));
        const auto t0 = std::chrono::steady_clock::now();
        mgr.reset();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(ms < 2000);
        expect(interrupted.load());
        expect(threadExited.load());
    };

    "H10 takeCompletions 不 join：wake 回调内重入 take 立即取到，不等待 worker 收尾"_test = [] {
        std::atomic<int> inWake{0};
        std::atomic<int> wakeCount{0};
        std::vector<CLFSubagentCompletion> fromWake;
        std::mutex mu;
        CLFSubagentManager mgr(baseCfg(), [](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_run = [] { return outcome(CLFTurnOutcome::Status::Completed, "reentrant"); };
            return c;
        });
        mgr.setWakeCallback([&] {
            ++wakeCount;
            ++inWake;
            auto batch = mgr.takeCompletions();   // worker 尚未返回，重入 take 不阻塞
            { std::lock_guard<std::mutex> lk(mu); fromWake = std::move(batch); }
            --inWake;
        });
        std::string id, err;
        expect(mgr.launch("reentrant", "brief", "t", id, err));
        expect(waitUntil([&] { return wakeCount.load() == 1 && inWake.load() == 0; }));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        std::lock_guard<std::mutex> lk(mu);
        expect(fromWake.size() == 1_ul);
        if (fromWake.size() == 1_ul) expect(fromWake[0].m_text == std::string("reentrant"));
        expect(mgr.takeCompletions().empty());
    };

    "H11 结果截断：>max 字符 → 头60%+尾40%+标记，UTF-8 安全、长度有界"_test = [] {
        CLFAgentConfig cfg = baseCfg();
        cfg.m_subagentResultMaxChars = 200;
        std::string longText = "HEAD_MARK_" + std::string(2000, 'a');
        for (int i = 0; i < 200; ++i) longText += "中文";
        longText += "_TAIL_MARK";
        CLFSubagentManager mgr(cfg, [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_run = [longText] { return outcome(CLFTurnOutcome::Status::Completed, longText); };
            return c;
        });
        std::string id, err;
        expect(mgr.launch("trunc", "brief", "t", id, err));
        expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            const auto& c = batch[0];
            expect(c.m_info.m_status == CLFSubagentStatus::Completed);
            expect(c.m_text.find("HEAD_MARK") != std::string::npos);
            expect(c.m_text.find("_TAIL_MARK") != std::string::npos);
            expect(c.m_text.find("已截断，完整过程见子会话文件") != std::string::npos);
            expect(c.m_text.size() <= 200_ul);
            // UTF-8 合法（逐字节按首字节检查长度）
            bool valid = true;
            for (size_t i = 0; i < c.m_text.size();) {
                const unsigned char b = static_cast<unsigned char>(c.m_text[i]);
                size_t len = b < 0x80 ? 1 : (b >= 0xF0 ? 4 : (b >= 0xE0 ? 3 : (b >= 0xC0 ? 2 : 0)));
                if (len == 0 || i + len > c.m_text.size()) { valid = false; break; }
                for (size_t k = 1; k < len; ++k)
                    if ((static_cast<unsigned char>(c.m_text[i + k]) & 0xC0) != 0x80) valid = false;
                i += len;
            }
            expect(valid);
        }
    };

    "H12 launch 快速返回：factory 睡 300ms，launch <50ms 返回"_test = [] {
        std::atomic<bool> factoryEntered{false};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) {
            factoryEntered = true;
            std::this_thread::sleep_for(300ms);
            auto c = std::make_unique<FakeChild>();
            c->m_run = [] { return outcome(CLFTurnOutcome::Status::Completed, "slow-factory-ok"); };
            return c;
        });
        std::string id, err;
        const auto t0 = std::chrono::steady_clock::now();
        expect(mgr.launch("slow", "brief", "t", id, err));
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(ms < 50);
        expect(waitUntil([&] { return factoryEntered.load(); }));
        expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }, 3000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_text == std::string("slow-factory-ok"));
    };

    "H13 hasPendingWork/waitForIdle：无任务立即返回、有任务等到完成、完成后未取仍有 pending"_test = [] {
        std::atomic<bool> release{false}, started{false}, finished{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(baseCfg(), [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<FakeChild>();
            c->m_run = [&] {
                started = true;
                while (!release.load()) std::this_thread::sleep_for(1ms);
                finished = true;
                return outcome(CLFTurnOutcome::Status::Completed, "idle-ok");
            };
            return c;
        });
        expect(!mgr.hasPendingWork());
        const auto t0 = std::chrono::steady_clock::now();
        mgr.waitForIdle();
        expect(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count() < 500);

        std::string id, err;
        expect(mgr.launch("idle", "brief", "t", id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.hasPendingWork());
        std::atomic<bool> idleReturned{false};
        std::thread waiter([&] { mgr.waitForIdle(); idleReturned = true; });
        std::this_thread::sleep_for(50ms);
        expect(!idleReturned.load());
        release = true;
        expect(waitUntil([&] { return idleReturned.load(); }));
        waiter.join();
        expect(finished.load());
        expect(mgr.activeCount() == 0);
        expect(mgr.hasPendingWork());   // 完成未取 → 仍 pending
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        expect(!mgr.hasPendingWork());
    };

    "H14/附加 spec：stream/contextCompression 强制 false；securityMode/vision/depth/name/brief 校验与 historyDir 继承"_test = [] {
        std::mutex mu;
        std::vector<CLFSubagentSpec> specs;
        CLFAgentConfig cfg = baseCfg();
        cfg.m_stream = true;
        cfg.m_contextCompression = true;
        cfg.m_securityMode = "config-mode";
        cfg.m_imageInput = false;
        cfg.m_subagentMaxDepth = 2;
        std::atomic<bool> release{false}, started{false}, finished{false};
        std::atomic<int> interrupts{0};
        CLFSubagentManager mgr(cfg, [&](const CLFSubagentSpec& s) {
            { std::lock_guard<std::mutex> lk(mu); specs.push_back(s); }
            return makeBlockingChild(release, started, interrupts, finished);
        });
        std::string parentMode = "edit";
        bool visionOn = true;
        mgr.setParentSessionFileGetter([] { return std::string("C:/base/doc/contextHistory/2026-12-11_10-00-00_Title.jsonl"); });
        mgr.setParentSecurityModeGetter([&] { return parentMode; });
        mgr.setParentVisionEnabledGetter([&] { return visionOn; });
        std::string id, err;
        expect(mgr.launch("  reviewer\n\tX  ", "brief text", "turn-7", id, err));
        expect(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return !specs.empty(); }));
        if (!specs.empty()) {
            const auto& s = specs[0];
            expect(!s.m_config.m_stream);
            expect(!s.m_config.m_contextCompression);
            expect(s.m_securityMode == std::string("edit"));
            expect(s.m_visionEnabled);
            expect(s.m_depth == 1);
            expect(s.m_allowSubagent);
            expect(s.m_name == std::string("reviewer X"));
            expect(s.m_brief == std::string("brief text"));
            expect(s.m_historyDir.find("subagents") != std::string::npos);
            expect(s.m_historyDir.find("2026-12-11_10-00-00_Title") != std::string::npos);
        }
        release = true;
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        mgr.takeCompletions();

        // 校验失败：空 brief / 超长 / 空 factory
        std::string id2, err2;
        expect(!mgr.launch("n", "", "t", id2, err2));
        expect(!err2.empty());
        expect(!mgr.launch("n", std::string(33 * 1024, 'x'), "t", id2, err2));
        expect(err2.find("32768") != std::string::npos);
        CLFSubagentManager noFactory(baseCfg(), {});
        expect(!noFactory.launch("n", "brief", "t", id2, err2));
        expect(!err2.empty());

        // 无 runtime getter 时 vision 回退 config.m_imageInput；name 截断≤40码点
        CLFAgentConfig cfg2 = baseCfg(); cfg2.m_imageInput = true;
        std::mutex mu2; CLFSubagentSpec spec2; bool have2 = false;
        CLFSubagentManager m2(cfg2, [&](const CLFSubagentSpec& s) {
            { std::lock_guard<std::mutex> lk(mu2); spec2 = s; have2 = true; }
            auto c = std::make_unique<FakeChild>();
            c->m_run = [] { return outcome(CLFTurnOutcome::Status::Completed, "v"); };
            return c;
        });
        std::string longName;
        for (int i = 0; i < 60; ++i) longName += "名";
        expect(m2.launch(longName, "brief", "t", id2, err2));
        expect(waitUntil([&] { return have2; }));
        {
            std::lock_guard<std::mutex> lk(mu2);
            expect(spec2.m_visionEnabled);
            expect(spec2.m_name.size() == 40 * 3);   // 每个“名”UTF-8 3 字节，40 码点
        }
        expect(waitUntil([&] { return m2.activeCount() == 0; }));
    };
};

int main() {
    CLF::CLFCore::CLFLogger::instance().warn("qa_CLFSubagentManager start");
}
