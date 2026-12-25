// qa_CLFAsyncTaskManager.cpp — B1 共享异步任务底座测试（设计 §二、测试 AB-01～19）
// 确定性门控 fake work；不使用真实网络/长 sleep。

#include <boost/ut.hpp>
#include <cstdio>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "CLFCore/CLFAsyncTaskManager.hpp"
#include "CLFCore/CLFLogger.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFAsyncTaskCompletion;
using CLF::CLFCore::CLFAsyncTaskContext;
using CLF::CLFCore::CLFAsyncTaskInfo;
using CLF::CLFCore::CLFAsyncTaskManager;
using CLF::CLFCore::CLFAsyncTaskResult;
using CLF::CLFCore::CLFAsyncTaskSpec;
using CLF::CLFCore::CLFAsyncTaskStatus;
using CLF::CLFCore::clfAsyncTaskStatusFromString;
using CLF::CLFCore::clfAsyncTaskStatusToString;

namespace {

struct TestResult : CLFAsyncTaskResult {
    std::string m_text;
    explicit TestResult(std::string text) : m_text(std::move(text)) {}
};

bool waitUntil(const std::function<bool()>& pred, int timeoutMs = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

bool looksLikeJobId(const std::string& id) {
    if (id.size() != 12) return false;   // "job-" + 8 hex
    if (id.compare(0, 4, "job-") != 0) return false;
    for (size_t i = 4; i < id.size(); ++i) {
        const char c = id[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

CLFAsyncTaskSpec simpleSpec(std::function<void(CLFAsyncTaskContext&)> work) {
    CLFAsyncTaskSpec spec;
    spec.m_kind = "test_kind";
    spec.m_label = "test-label";
    spec.m_idPrefix = "job";
    spec.m_work = std::move(work);
    return spec;
}

} // anonymous namespace

const boost::ut::suite<"CLFAsyncTaskManager"> tests = [] {
    "AB-01 launch 回执/信息/不阻塞"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<bool> started{false};
        std::atomic<bool> release{false};
        CLFAsyncTaskSpec spec = simpleSpec([&](CLFAsyncTaskContext& ctx) {
            started = true;
            while (!release.load()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Completed, "done", nullptr);
        });
        std::string id, err;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = mgr.launch(spec, id, err);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(ok);
        expect(err.empty());
        expect(looksLikeJobId(id));
        expect(elapsed < 500);
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.activeCount() == 1);
        const auto tasks = mgr.listTasks();
        expect(tasks.size() == 1_ul);
        if (tasks.size() == 1_ul) {
            expect(tasks[0].m_taskId == id);
            expect(tasks[0].m_kind == std::string("test_kind"));
            expect(tasks[0].m_label == std::string("test-label"));
            expect(tasks[0].m_status == CLFAsyncTaskStatus::Running);
            expect(tasks[0].m_durationMs == 0);
            expect(tasks[0].m_startedAt.time_since_epoch().count() > 0);
        }
        release = true;
        mgr.waitForIdle();
        expect(mgr.activeCount() == 0);
    };

    "AB-02 maxActive 拒绝与终态后放行"_test = [] {
        CLFAsyncTaskManager mgr(2);
        std::atomic<bool> startCount{false};
        std::atomic<bool> releaseA{false}, releaseB{false}, releaseD{false};
        auto makeWork = [](std::atomic<bool>& rel) {
            return [&rel](CLFAsyncTaskContext& ctx) {
                while (!rel.load()) std::this_thread::sleep_for(1ms);
                ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
            };
        };
        CLFAsyncTaskSpec a = simpleSpec(makeWork(releaseA));
        CLFAsyncTaskSpec b = simpleSpec(makeWork(releaseB));
        std::string idA, idB, idC, idD, err;
        expect(mgr.launch(a, idA, err));
        expect(mgr.launch(b, idB, err));
        CLFAsyncTaskSpec c = simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "never", nullptr);
        });
        expect(!mgr.launch(c, idC, err));
        expect(err.find("max active") != std::string::npos);
        expect(err.find("2") != std::string::npos);
        expect(mgr.activeCount() == 2);
        releaseA = true;
        expect(waitUntil([&] { return mgr.activeCount() == 1; }));
        CLFAsyncTaskSpec d = simpleSpec(makeWork(releaseD));
        expect(mgr.launch(d, idD, err));
        expect(mgr.activeCount() == 2);
        releaseB = releaseD = true;
        mgr.waitForIdle();
        expect(mgr.activeCount() == 0);
    };

    "AB-03 非法 spec/前缀净化/maxActive(0)/50 个 id 唯一"_test = [] {
        {
            CLFAsyncTaskManager mgr(4);
            CLFAsyncTaskSpec empty;
            std::string id, err;
            expect(!mgr.launch(empty, id, err));
            expect(!err.empty());
            expect(mgr.activeCount() == 0);
        }
        {
            CLFAsyncTaskManager mgr(4);
            CLFAsyncTaskSpec spec = simpleSpec([](CLFAsyncTaskContext& ctx) {
                ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
            });
            spec.m_idPrefix = "Bad Prefix!@#";
            std::string id, err;
            expect(mgr.launch(spec, id, err));
            // prefix 净化后只留小写字母/数字/下划线 → "badprefix-xxxxxxxx"
            expect(id.size() == 18_ul);
            expect(id.compare(0, 10, "badprefix-") == 0);
            for (size_t i = 10; i < id.size(); ++i) {
                const char c = id[i];
                expect((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
            }
            mgr.waitForIdle();
            mgr.discardCompletions();
        }
        {
            CLFAsyncTaskManager mgr(0);   // 0 → 1
            std::atomic<bool> release{false};
            CLFAsyncTaskSpec spec = simpleSpec([&](CLFAsyncTaskContext& ctx) {
                while (!release.load()) std::this_thread::sleep_for(1ms);
                ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
            });
            std::string id, err;
            expect(mgr.launch(spec, id, err));
            std::string id2, err2;
            expect(!mgr.launch(spec, id2, err2));
            expect(err2.find("1") != std::string::npos);
            release = true;
            mgr.waitForIdle();
        }
        {
            CLFAsyncTaskManager mgr(4);
            std::set<std::string> ids;
            for (int i = 0; i < 50; ++i) {
                CLFAsyncTaskSpec spec = simpleSpec([](CLFAsyncTaskContext& ctx) {
                    ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
                });
                std::string id, err;
                expect(mgr.launch(spec, id, err));
                expect(looksLikeJobId(id));
                ids.insert(id);
                mgr.waitForIdle();
                mgr.discardCompletions();
            }
            expect(ids.size() == 50_ul);
        }
    };

    "AB-04 完成队列/result/时长/endedAt"_test = [] {
        CLFAsyncTaskManager mgr(4);
        auto res = std::make_shared<TestResult>("payload-42");
        CLFAsyncTaskSpec spec = simpleSpec([res](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "done", res);
        });
        std::string id, err;
        expect(mgr.launch(spec, id, err));
        mgr.waitForIdle();
        expect(mgr.activeCount() == 0);
        expect(mgr.hasCompletions());
        expect(mgr.hasPendingWork());
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_taskId == id);
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            expect(batch[0].m_info.m_detail == std::string("done"));
            expect(batch[0].m_info.m_durationMs >= 0);
            expect(batch[0].m_info.m_endedAt >= batch[0].m_info.m_startedAt);
            auto typed = std::dynamic_pointer_cast<const TestResult>(batch[0].m_result);
            expect(typed != nullptr);
            if (typed) expect(typed->m_text == std::string("payload-42"));
        }
        expect(!mgr.hasCompletions());
        expect(mgr.takeCompletions().empty());
        expect(!mgr.hasPendingWork());
    };

    "AB-05 takeCompletions 不 join：worker 收尾阻塞时仍可立即取走"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<bool> allowReturn{false};
        std::atomic<bool> finished{false};
        CLFAsyncTaskSpec spec = simpleSpec([&](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "before-return", nullptr);
            finished = true;
            while (!allowReturn.load()) std::this_thread::sleep_for(1ms);
        });
        std::string id, err;
        expect(mgr.launch(spec, id, err));
        expect(waitUntil([&] { return finished.load(); }));
        expect(mgr.hasCompletions());
        const auto t0 = std::chrono::steady_clock::now();
        auto batch = mgr.takeCompletions();
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(elapsed < 500);
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
        }
        allowReturn = true;
        mgr.waitForIdle();
    };

    "AB-06 失败路径：异常/未 finish/非法 finish(Running)"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::string id, err;
        expect(mgr.launch(simpleSpec([](CLFAsyncTaskContext&) {
            throw std::runtime_error("boom");
        }), id, err));
        mgr.waitForIdle();
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);
            expect(batch[0].m_info.m_detail.find("exception: boom") != std::string::npos);
        }

        expect(mgr.launch(simpleSpec([](CLFAsyncTaskContext&) {
            // 正常返回但从未 finish
        }), id, err));
        mgr.waitForIdle();
        batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);
            expect(batch[0].m_info.m_detail.find("ended without terminal state") != std::string::npos);
        }

        std::atomic<bool> runningFinishReturned{true};
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            runningFinishReturned = ctx.finish(CLFAsyncTaskStatus::Running, "invalid", nullptr);
        }), id, err));
        // launcher 的无效 finish 返回后，runTask 的 "never finished" 兜底才会把任务
        // 置为终态；不能仅以 waitForIdle 证明 lambda 末尾的写回已经发生。
        expect(waitUntil([&] { return !runningFinishReturned.load(); }));
        mgr.waitForIdle();
        expect(!runningFinishReturned.load());
        batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);
        }
    };

    "AB-07 显式 Failed 与重复 finish 只生效一次"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<bool> first{false}, second{false};
        std::atomic<bool> workReturned{false};
        std::string id, err;
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            first = ctx.finish(CLFAsyncTaskStatus::Failed, "explicit-fail", nullptr);
            second = ctx.finish(CLFAsyncTaskStatus::Completed, "late-success", nullptr);
            workReturned = true;
        }), id, err));
        // ctx.finish() 在 worker 执行 finishTask 内就把 phase 置 Terminal 并通知
        // waitForIdle；但 finish 返回后人才赋值 first/second。须等 work 本体完成，
        // 否则高负载下 waitForIdle 可以先返回，first 仍为初始值 false。
        expect(waitUntil([&] { return workReturned.load(); }));
        mgr.waitForIdle();
        expect(first.load());
        expect(!second.load());
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);
            expect(batch[0].m_info.m_detail == std::string("explicit-fail"));
            expect(batch[0].m_result == nullptr);
        }
        expect(mgr.listTasks().empty());
    };

    "AB-08 cancel 强制 Cancelled：不入队/不 wake/onTerminal 得到 Cancelled"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<int> wakeCount{0};
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::mutex infoMu;
        CLFAsyncTaskInfo terminalInfo;
        int terminalCalls = 0;
        std::atomic<bool> started{false};
        std::atomic<bool> finishReturned{false};
        auto res = std::make_shared<TestResult>("should-not-deliver");
        CLFAsyncTaskSpec spec = simpleSpec([&](CLFAsyncTaskContext& ctx) {
            started = true;
            while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
            expect(ctx.cancelSource() == std::string("kill"));
            finishReturned = ctx.finish(CLFAsyncTaskStatus::Completed, "should-not-win", res);
        });
        spec.m_onTerminal = [&](const CLFAsyncTaskInfo& info, const CLFAsyncTaskResult*) {
            std::lock_guard<std::mutex> lk(infoMu);
            terminalInfo = info;
            ++terminalCalls;
        };
        std::string id, err;
        expect(mgr.launch(spec, id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.cancel(id, "kill"));
        // 同 AB-07：finishReturned 是 ctx.finish() 返回后 worker 的写回，
        // waitForIdle 只等 phase==Terminal，不等该写回。等待它被写为 true。
        expect(waitUntil([&] { return finishReturned.load(); }));
        mgr.waitForIdle();
        expect(finishReturned.load());
        expect(mgr.takeCompletions().empty());
        expect(wakeCount.load() == 0);
        expect(mgr.activeCount() == 0);
        {
            std::lock_guard<std::mutex> lk(infoMu);
            expect(terminalCalls == 1);
            expect(terminalInfo.m_status == CLFAsyncTaskStatus::Cancelled);
            expect(terminalInfo.m_detail.find("cancelled(kill)") != std::string::npos);
        }
    };

    "AB-09 cancel 边界：已完成/未知/重复取消"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<bool> started{false};
        std::string id, err;
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            started = true;
            while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Completed, "late", nullptr);
        }), id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.cancel(id, "kill"));
        expect(!mgr.cancel(id, "kill"));   // 幂等：第二次不再受理
        mgr.waitForIdle();

        std::string id2, err2;
        expect(mgr.launch(simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
        }), id2, err2));
        mgr.waitForIdle();
        expect(!mgr.cancel(id2, "kill"));      // 已终态
        expect(!mgr.cancel("job-doesnotexist", "kill"));
        mgr.discardCompletions();
    };

    "AB-10 setCancelHandler：已取消立即锁外调用一次；重复取消不重复"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<int> handlerCalls{0};
        std::atomic<int> activeInCallback{-1};
        std::atomic<bool> started{false};
        std::atomic<bool> allowFinish{false};
        std::string id, err;
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            ctx.setCancelHandler([&] {
                activeInCallback.store(mgr.activeCount());
                ++handlerCalls;
            });
            started = true;
            while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
            // 取消处理器在 cancel() 返回前已同步锁外调用；在断言其 activeCount
            // 重入结果前，worker 不得抢先 finish 把状态切到终态（否则是测试竞态，
            // 并非回调内重入失败）。
            while (!allowFinish.load()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Cancelled, "self", nullptr);
        }), id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.cancel(id, "kill"));
        expect(handlerCalls.load() == 1);
        expect(activeInCallback.load() == 1);   // 回调锁外可重入查询
        expect(!mgr.cancel(id, "kill"));
        expect(handlerCalls.load() == 1);
        allowFinish = true;
        mgr.waitForIdle();
        expect(mgr.takeCompletions().empty());

        // 先 cancel 后注册：setCancelHandler 立即锁外调用一次
        std::atomic<bool> allowRegister{false};
        std::atomic<int> lateHandlerCalls{0};
        std::atomic<int> started2{0};
        std::string id2, err2;
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            started2 = 1;
            while (!allowRegister.load()) std::this_thread::sleep_for(1ms);
            ctx.setCancelHandler([&] { ++lateHandlerCalls; });
            while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Cancelled, "self2", nullptr);
            started2 = 2;
        }), id2, err2));
        expect(waitUntil([&] { return started2.load() == 1; }));
        expect(mgr.cancel(id2, "clear"));
        expect(lateHandlerCalls.load() == 0);   // 尚无 handler
        allowRegister = true;
        expect(waitUntil([&] { return lateHandlerCalls.load() == 1; }));
        expect(waitUntil([&] { return started2.load() == 2; }));
        mgr.waitForIdle();
        expect(lateHandlerCalls.load() == 1);
    };

    "AB-11 wake：每终态恰一次、可重入、异常隔离、取消不 wake、空回调安全"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<int> wakeCount{0};
        std::atomic<int> activeInWake{-1};
        mgr.setWakeCallback([&] {
            activeInWake.store(mgr.activeCount());
            (void)mgr.listTasks();
            ++wakeCount;
        });
        std::string id, err;
        expect(mgr.launch(simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
        }), id, err));
        mgr.waitForIdle();
        expect(waitUntil([&] { return wakeCount.load() == 1; }));
        expect(activeInWake.load() == 0);
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);

        // callback 抛异常不杀 worker；completion 仍可 take
        mgr.setWakeCallback([] { throw std::runtime_error("wake-throw"); });
        expect(mgr.launch(simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Failed, "fail-ok", nullptr);
        }), id, err));
        mgr.waitForIdle();
        expect(waitUntil([&] { return mgr.hasCompletions(); }));
        batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);

        // nullptr callback 安全；取消不 wake
        mgr.setWakeCallback(nullptr);
        expect(mgr.launch(simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "no-callback", nullptr);
        }), id, err));
        mgr.waitForIdle();
        mgr.discardCompletions();
        expect(wakeCount.load() == 1);

        std::atomic<int> wakeAfterCancel{0};
        mgr.setWakeCallback([&] { ++wakeAfterCancel; });
        std::atomic<bool> started{false};
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            started = true;
            while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Completed, "late", nullptr);
        }), id, err));
        expect(waitUntil([&] { return started.load(); }));
        expect(mgr.cancel(id, "kill"));
        mgr.waitForIdle();
        expect(wakeAfterCancel.load() == 0);
        expect(mgr.takeCompletions().empty());
    };

    "AB-12 顺序与 Finishing：onLaunched < work < onTerminal < 入队/wake；期间不误报空闲"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::mutex orderMu;
        std::vector<std::string> order;
        auto pushOrder = [&](const std::string& s) {
            std::lock_guard<std::mutex> lk(orderMu);
            order.push_back(s);
        };
        std::atomic<bool> workStarted{false};
        std::atomic<bool> terminalEntered{false};
        std::atomic<bool> allowTerminal{false};
        std::atomic<int> wakeCount{0};
        mgr.setWakeCallback([&] { pushOrder("wake"); ++wakeCount; });

        CLFAsyncTaskSpec spec = simpleSpec([&](CLFAsyncTaskContext& ctx) {
            workStarted = true;
            pushOrder("work-start");
            ctx.finish(CLFAsyncTaskStatus::Completed, "done", nullptr);
            workStarted = false;
        });
        spec.m_onLaunched = [&](const CLFAsyncTaskInfo& info) {
            pushOrder("launched");
            // work 尚未开始（onLaunched 在起线程前）
            expect(!workStarted.load());
            expect(info.m_status == CLFAsyncTaskStatus::Running);
        };
        spec.m_onTerminal = [&](const CLFAsyncTaskInfo& info, const CLFAsyncTaskResult*) {
            pushOrder("terminal");
            expect(info.m_status == CLFAsyncTaskStatus::Completed);
            terminalEntered = true;
            while (!allowTerminal.load()) std::this_thread::sleep_for(1ms);
        };
        std::string id, err;
        expect(mgr.launch(spec, id, err));
        expect(waitUntil([&] { return terminalEntered.load(); }));
        // Finishing 窗口：对外仍 active/Running，尚未入队、不允许 cancel 抢改
        expect(mgr.activeCount() == 1);
        const auto during = mgr.listTasks();
        expect(during.size() == 1_ul);
        if (during.size() == 1_ul) expect(during[0].m_status == CLFAsyncTaskStatus::Running);
        expect(!mgr.hasCompletions());
        expect(mgr.hasPendingWork());
        expect(!mgr.cancel(id, "kill"));
        std::atomic<bool> idleReturned{false};
        std::thread waiter([&] { mgr.waitForIdle(); idleReturned = true; });
        std::this_thread::sleep_for(30ms);
        expect(!idleReturned.load());
        expect(wakeCount.load() == 0);

        allowTerminal = true;
        expect(waitUntil([&] { return wakeCount.load() == 1; }));
        waiter.join();
        expect(idleReturned.load());
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        {
            std::lock_guard<std::mutex> lk(orderMu);
            expect(order.size() >= 4_ul);
            if (order.size() >= 4_ul) {
                expect(order[0] == std::string("launched"));
                expect(order[1] == std::string("work-start"));
                expect(order[2] == std::string("terminal"));
                expect(order[3] == std::string("wake"));
            }
        }

        // Cancelled 也调用 onTerminal 恰一次（无入队/无 wake）
        std::atomic<int> cancelledTerminalCalls{0};
        std::atomic<bool> startedCancel{false};
        CLFAsyncTaskSpec cancelSpec = simpleSpec([&](CLFAsyncTaskContext& ctx) {
            startedCancel = true;
            while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Completed, "late", nullptr);
        });
        cancelSpec.m_onTerminal = [&](const CLFAsyncTaskInfo& info, const CLFAsyncTaskResult*) {
            expect(info.m_status == CLFAsyncTaskStatus::Cancelled);
            ++cancelledTerminalCalls;
        };
        std::string idc, errc;
        expect(mgr.launch(cancelSpec, idc, errc));
        expect(waitUntil([&] { return startedCancel.load(); }));
        expect(mgr.cancel(idc, "kill"));
        mgr.waitForIdle();
        expect(cancelledTerminalCalls.load() == 1);
        expect(wakeCount.load() == 1);   // 取消没有新 wake
    };

    "AB-13 onLaunched/onTerminal 抛异常仅 warn，不影响启动/完成/wake"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<int> wakeCount{0};
        mgr.setWakeCallback([&] { ++wakeCount; });
        CLFAsyncTaskSpec spec = simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "still-done", nullptr);
        });
        spec.m_onLaunched = [](const CLFAsyncTaskInfo&) { throw std::runtime_error("launch-hook-boom"); };
        spec.m_onTerminal = [](const CLFAsyncTaskInfo&, const CLFAsyncTaskResult*) {
            throw std::runtime_error("terminal-hook-boom");
        };
        std::string id, err;
        expect(mgr.launch(spec, id, err));
        mgr.waitForIdle();
        expect(waitUntil([&] { return wakeCount.load() == 1; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            expect(batch[0].m_info.m_detail == std::string("still-done"));
        }
    };

    "AB-14 hasPendingWork / waitForIdle 语义"_test = [] {
        CLFAsyncTaskManager mgr(4);
        expect(!mgr.hasPendingWork());
        expect(!mgr.hasCompletions());
        const auto t0 = std::chrono::steady_clock::now();
        mgr.waitForIdle();
        expect(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count() < 500);

        std::atomic<bool> release{false};
        std::string id, err;
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            while (!release.load()) std::this_thread::sleep_for(1ms);
            ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
        }), id, err));
        expect(mgr.hasPendingWork());
        expect(mgr.hasCompletions() == false);
        std::atomic<bool> idleReturned{false};
        std::thread waiter([&] { mgr.waitForIdle(); idleReturned = true; });
        std::this_thread::sleep_for(50ms);
        expect(!idleReturned.load());
        release = true;
        expect(waitUntil([&] { return idleReturned.load(); }));
        waiter.join();
        expect(mgr.activeCount() == 0);
        expect(mgr.hasCompletions());
        expect(mgr.hasPendingWork());
        mgr.waitForIdle();   // active0，立即返回
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        expect(!mgr.hasCompletions());
        expect(!mgr.hasPendingWork());
    };

    "AB-15 cancelAll/cancelAllAndJoin/discardCompletions"_test = [] {
        CLFAsyncTaskManager mgr(4);
        std::atomic<int> wakeCount{0};
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::atomic<int> started{0};
        std::atomic<int> sawSource{0};
        auto makeWork = [&] {
            return [&](CLFAsyncTaskContext& ctx) {
                ++started;
                while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
                if (ctx.cancelSource() == std::string("resume")) ++sawSource;
                ctx.finish(CLFAsyncTaskStatus::Completed, "late", nullptr);
            };
        };
        CLFAsyncTaskSpec s1 = simpleSpec(makeWork());
        CLFAsyncTaskSpec s2 = simpleSpec(makeWork());
        std::string id1, id2, err;
        expect(mgr.launch(s1, id1, err));
        expect(mgr.launch(s2, id2, err));
        expect(waitUntil([&] { return started.load() == 2; }));
        expect(mgr.cancelAll("resume") == 2);
        mgr.waitForIdle();
        expect(sawSource.load() == 2);
        expect(wakeCount.load() == 0);
        expect(mgr.takeCompletions().empty());
        mgr.cancelAllAndJoin("resume");
        mgr.cancelAllAndJoin("resume");   // 幂等
        expect(mgr.activeCount() == 0);

        std::atomic<bool> startedOne{false};
        expect(mgr.launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
            startedOne = true;
            ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
        }), id1, err));
        mgr.waitForIdle();
        expect(mgr.hasCompletions());
        mgr.discardCompletions();
        expect(!mgr.hasCompletions());
        expect(!mgr.hasPendingWork());
        // waitForIdle 只保证 activeCount==0；wake 是解锁后独立调用，须等待其完成。
        expect(waitUntil([&] { return wakeCount.load() == 1; }));   // 仅完成任务一次
        expect(wakeCount.load() == 1);
    };

    "AB-16 析构：取消运行中任务并 join，不挂起；再次显式调用幂等"_test = [] {
        std::atomic<bool> started{false};
        std::atomic<bool> exitSourceSeen{false};
        std::atomic<bool> finished{false};
        {
            auto mgr = std::make_unique<CLFAsyncTaskManager>(4);
            std::string id, err;
            expect(mgr->launch(simpleSpec([&](CLFAsyncTaskContext& ctx) {
                started = true;
                while (!ctx.cancelRequested()) std::this_thread::sleep_for(1ms);
                exitSourceSeen = (ctx.cancelSource() == std::string("exit"));
                ctx.finish(CLFAsyncTaskStatus::Completed, "late", nullptr);
                finished = true;
            }), id, err));
            expect(waitUntil([&] { return started.load(); }));
            const auto t0 = std::chrono::steady_clock::now();
            mgr.reset();   // 析构 → cancelAllAndJoin("exit")
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            expect(ms < 2000);
            expect(exitSourceSeen.load());
            expect(finished.load());
        }
        // 已正常结束的 manager 重复 cancelAllAndJoin / 析构不崩
        CLFAsyncTaskManager mgr2(2);
        mgr2.cancelAllAndJoin("exit");
        std::string id, err;
        expect(mgr2.launch(simpleSpec([](CLFAsyncTaskContext& ctx) {
            ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
        }), id, err));
        mgr2.waitForIdle();
        mgr2.cancelAllAndJoin("exit");
    };

    "AB-17 并发压力：16 任务并发、一半取消、完成队列不重不漏"_test = [] {
        CLFAsyncTaskManager mgr(16);
        std::atomic<int> wakeCount{0};
        mgr.setWakeCallback([&] { ++wakeCount; });
        constexpr int N = 16;
        std::vector<std::atomic<bool>> release(N);
        for (auto& f : release) f.store(false);
        std::atomic<int> started{0};
        std::vector<std::string> ids(N);
        std::string err;
        for (int i = 0; i < N; ++i) {
            CLFAsyncTaskSpec spec = simpleSpec([&, i](CLFAsyncTaskContext& ctx) {
                ++started;
                while (!release[i].load()) {
                    if (ctx.cancelRequested()) {
                        ctx.finish(CLFAsyncTaskStatus::Completed, "cancelled", nullptr);
                        return;
                    }
                    std::this_thread::sleep_for(1ms);
                }
                if (i % 4 == 0) ctx.finish(CLFAsyncTaskStatus::Failed, "fake-fail", nullptr);
                else ctx.finish(CLFAsyncTaskStatus::Completed, "ok", nullptr);
            });
            expect(mgr.launch(spec, ids[i], err));
        }
        expect(waitUntil([&] { return started.load() == N; }));
        int cancelled = 0;
        for (int i = 0; i < N; i += 2) {
            if (mgr.cancel(ids[i], "kill")) ++cancelled;
        }
        expect(cancelled == N / 2);
        for (auto& f : release) f.store(true);
        mgr.waitForIdle();
        auto batch = mgr.takeCompletions();
        expect(batch.size() == static_cast<size_t>(N / 2));
        std::set<std::string> seen;
        int completed = 0, failed = 0;
        for (const auto& c : batch) {
            seen.insert(c.m_info.m_taskId);
            if (c.m_info.m_status == CLFAsyncTaskStatus::Completed) ++completed;
            if (c.m_info.m_status == CLFAsyncTaskStatus::Failed) ++failed;
        }
        expect(seen.size() == static_cast<size_t>(N / 2));
        expect(completed + failed == N / 2);
        expect(waitUntil([&] { return wakeCount.load() == N / 2; }));
        expect(mgr.activeCount() == 0);
        mgr.cancelAllAndJoin("test");
    };

    "AB-18 状态字符串映射全枚举 + 未知拒绝"_test = [] {
        for (auto s : {CLFAsyncTaskStatus::Running, CLFAsyncTaskStatus::Completed,
                       CLFAsyncTaskStatus::Failed, CLFAsyncTaskStatus::Cancelled}) {
            const std::string text = clfAsyncTaskStatusToString(s);
            expect(!text.empty());
            CLFAsyncTaskStatus parsed = CLFAsyncTaskStatus::Running;
            expect(clfAsyncTaskStatusFromString(text, parsed));
            expect(parsed == s);
        }
        CLFAsyncTaskStatus untouched = CLFAsyncTaskStatus::Failed;
        expect(!clfAsyncTaskStatusFromString("bogus", untouched));
        expect(untouched == CLFAsyncTaskStatus::Failed);
        expect(!clfAsyncTaskStatusFromString("", untouched));
    };

    "AB-19 take 返回的 result 在 manager 析构后仍有效"_test = [] {
        std::shared_ptr<const TestResult> kept;
        {
            auto mgr = std::make_unique<CLFAsyncTaskManager>(2);
            auto res = std::make_shared<TestResult>("kept-alive");
            std::string id, err;
            expect(mgr->launch(simpleSpec([res](CLFAsyncTaskContext& ctx) {
                ctx.finish(CLFAsyncTaskStatus::Completed, "ok", res);
            }), id, err));
            mgr->waitForIdle();
            auto batch = mgr->takeCompletions();
            expect(batch.size() == 1_ul);
            if (batch.size() == 1_ul) {
                kept = std::dynamic_pointer_cast<const TestResult>(batch[0].m_result);
                expect(kept != nullptr);
            }
            mgr.reset();   // 析构不应销毁已取出的 shared_ptr
        }
        expect(kept != nullptr);
        if (kept) expect(kept->m_text == std::string("kept-alive"));
    };
};

int main() {
    CLF::CLFCore::CLFLogger::instance().warn("qa_CLFAsyncTaskManager start");
}
