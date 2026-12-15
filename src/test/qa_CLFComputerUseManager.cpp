// qa_CLFComputerUseManager.cpp — CUA Manager 首切片：生命周期/gate/快照（FakeBackend/Clock）
// 本切片覆盖 MG-01/02/03 的核心状态机、MG-14/15/17 的 generation/快照/旧结果部分；
// 逐次确认、窗口 token、Armed/manifest、工具 authorize/result mapping 留后续切片。

#include <boost/ut.hpp>

#include "CLFCore/CLFComputerUseManager.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace boost::ut;
using namespace CLF::CLFCore;
using CLF::CLFCua::CLFCuaSteadyClock;

namespace {
struct FakeBackend final : ICLFCuaBackend {
    mutable std::mutex m_mu;
    mutable std::condition_variable m_cv;
    CLFCuaBackendStartResult m_startResult{true, "fake-helper-1.0", false, "", ""};
    CLFCuaBackendShutdownResult m_shutdownResult{true, "", ""};
    bool m_blockStart = false;
    bool m_blockShutdown = false;
    bool m_startEntered = false;
    bool m_shutdownEntered = false;
    bool m_releaseStart = false;
    bool m_releaseShutdown = false;
    int m_startCalls = 0;
    int m_shutdownCalls = 0;

    CLFCuaBackendStartResult start() override {
        std::unique_lock<std::mutex> lk(m_mu);
        ++m_startCalls;
        m_startEntered = true;
        m_cv.notify_all();
        if (m_blockStart) m_cv.wait(lk, [&] { return m_releaseStart; });
        return m_startResult;
    }
    CLFCuaBackendShutdownResult shutdown() override {
        std::unique_lock<std::mutex> lk(m_mu);
        ++m_shutdownCalls;
        m_shutdownEntered = true;
        m_cv.notify_all();
        if (m_blockShutdown) m_cv.wait(lk, [&] { return m_releaseShutdown; });
        return m_shutdownResult;
    }
    void setStartResult(CLFCuaBackendStartResult result) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_startResult = std::move(result);
    }
    void setShutdownResult(CLFCuaBackendShutdownResult result) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_shutdownResult = std::move(result);
    }
    void blockStart(bool block) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_blockStart = block;
        if (block) m_releaseStart = false;
    }
    void blockShutdown(bool block) {
        std::lock_guard<std::mutex> lk(m_mu);
        m_blockShutdown = block;
        if (block) m_releaseShutdown = false;
    }
    void releaseStart() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_releaseStart = true;
        m_cv.notify_all();
    }
    void releaseShutdown() {
        std::lock_guard<std::mutex> lk(m_mu);
        m_releaseShutdown = true;
        m_cv.notify_all();
    }
    bool waitStartEntered(unsigned ms = 3000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return m_startEntered; });
    }
    bool waitShutdownEntered(unsigned ms = 3000) {
        std::unique_lock<std::mutex> lk(m_mu);
        return m_cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return m_shutdownEntered; });
    }
    int startCalls() const { std::lock_guard<std::mutex> lk(m_mu); return m_startCalls; }
    int shutdownCalls() const { std::lock_guard<std::mutex> lk(m_mu); return m_shutdownCalls; }
};

template <typename Pred>
bool eventually(Pred pred, unsigned guardMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(guardMs);
    for (;;) {
        if (pred()) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

struct ManagerFixture {
    std::shared_ptr<FakeBackend> backend = std::make_shared<FakeBackend>();
    std::shared_ptr<CLFCuaSteadyClock> clock = std::make_shared<CLFCuaSteadyClock>();
    std::unique_ptr<CLFComputerUseManager> manager;

    ManagerFixture() { reset(); }
    void reset() {
        manager = std::make_unique<CLFComputerUseManager>(backend, clock);
        manager->setMasterEnabled(true);
        manager->setModelVisionCapable(true);
        manager->setVisionEnabled(true);
        manager->setHelperPresent(true);
    }
    CLFComputerUseManager* operator->() { return manager.get(); }
    CLFComputerUseManager& operator*() { return *manager; }
};
} // namespace

suite qa_CLFComputerUseManager = [] {
    "MG-01：默认 master=false→on 得 CUA_DISABLED 留 Disabled 不 spawn；新会话不继承状态"_test = [] {
        auto backend = std::make_shared<FakeBackend>();
        CLFComputerUseManager manager(backend);
        expect(manager.state() == CLFComputerUseState::Disabled);
        const auto initial = manager.snapshot();
        expect(initial.m_state == CLFComputerUseState::Disabled);
        expect(initial.m_generation == 0u && initial.m_revision == 0u);
        expect(initial.m_observationState == CLFComputerUseObservationState::Closed);
        expect(initial.m_deniedCount == 0u);
        manager.setModelVisionCapable(true);
        manager.setVisionEnabled(true);
        manager.setHelperPresent(true);
        const auto r = manager.on();
        expect(!r.m_ok && r.m_errorCode == "CUA_DISABLED");
        expect(manager.state() == CLFComputerUseState::Disabled);
        expect(manager.snapshot().m_reasonCode == "CUA_DISABLED");
        expect(backend->startCalls() == 0);
        expect(manager.snapshot().m_generation == 0u);
        // 新 Manager 从 Disabled 开始，不继承任何旧会话状态。
        ManagerFixture old;
        expect(old->on().m_ok);
        expect(old.backend->waitStartEntered());
        old.backend->releaseStart();
        expect(eventually([&] { return old->state() == CLFComputerUseState::Ready; }));
        ManagerFixture fresh;
        expect(fresh->state() == CLFComputerUseState::Disabled);
        expect(fresh->snapshot().m_generation == 0u);
        expect(fresh->snapshot().m_reasonCode.empty());
    };

    "MG-02：master/模型/vision/helper 四项前置分别拒绝且不 spawn；全部满足仍未 on 时保持 Disabled"_test = [] {
        ManagerFixture m;
        m->setModelVisionCapable(false);
        auto r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_MODEL_UNSUPPORTED");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);
        expect(m->snapshot().m_reasonCode == "CUA_MODEL_UNSUPPORTED");

        m->setModelVisionCapable(true);
        m->setVisionEnabled(false);
        r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_VISION_OFF");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);

        m->setVisionEnabled(true);
        m->setHelperPresent(false);
        r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_UNSUPPORTED");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);

        m->setHelperPresent(true);
        m->setMasterEnabled(false);
        r = m->on();
        expect(!r.m_ok && r.m_errorCode == "CUA_DISABLED");
        expect(m->state() == CLFComputerUseState::Disabled && m.backend->startCalls() == 0);
        expect(m->snapshot().m_revision > 0u);
    };

    "MG-03/14：on 同步 Starting 非阻塞→后台 Ready；重复 on 拒；off 非阻塞 Stopping→Disabled 可再 on gen++"_test = [] {
        ManagerFixture m;
        m.backend->blockStart(true);
        const auto start = m->on();
        expect(start.m_ok);
        expect(m->state() == CLFComputerUseState::Starting);
        expect(m->snapshot().m_state == CLFComputerUseState::Starting);
        expect(m->snapshot().m_generation == 1u);
        expect(m.backend->waitStartEntered());
        const auto again = m->on();
        expect(!again.m_ok && again.m_errorCode == "CUA_NOT_READY");
        expect(m.backend->startCalls() == 1);
        expect(m->state() == CLFComputerUseState::Starting);
        m.backend->releaseStart();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m->helperVersion() == "fake-helper-1.0");
        expect(!m->sessionLocked());
        expect(m->snapshot().m_generation == 1u);
        expect(m.backend->startCalls() == 1);

        m.backend->blockShutdown(true);
        const auto off = m->requestOff();
        expect(off.m_ok);
        expect(m->state() == CLFComputerUseState::Stopping);
        expect(m->snapshot().m_generation == 2u);
        expect(m.backend->waitShutdownEntered());
        const auto duringStop = m->on();
        expect(!duringStop.m_ok && duringStop.m_errorCode == "CUA_NOT_READY");
        expect(m.backend->startCalls() == 1);
        expect(m->requestOff().m_ok); // Stopping 重复 off 幂等、不再增 gen/调用
        expect(m->snapshot().m_generation == 2u);
        expect(m.backend->shutdownCalls() == 1);
        m.backend->blockShutdown(false);
        m.backend->releaseShutdown();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        expect(m->helperVersion().empty());

        m.backend->releaseStart();
        m.backend->blockStart(false);
        expect(m->on().m_ok);
        expect(m->snapshot().m_generation == 3u);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m.backend->startCalls() == 2);
    };

    "MG-03/17：hello 失败→Faulted 不自动重启；Faulted 直接 on 拒；Faulted→off→Stopping→Disabled 后可重新 on"_test = [] {
        ManagerFixture m;
        m.backend->setStartResult(CLFCuaBackendStartResult{false, "", false, "CUA_TIMEOUT", "hello timeout"});
        m.backend->blockStart(true);
        expect(m->on().m_ok);
        expect(m->state() == CLFComputerUseState::Starting);
        expect(m.backend->waitStartEntered());
        m.backend->releaseStart();
        expect(eventually([&] { return m->state() == CLFComputerUseState::Faulted; }));
        expect(m->snapshot().m_reasonCode == "CUA_TIMEOUT");
        expect(m.backend->startCalls() == 1);
        const auto directOn = m->on();
        expect(!directOn.m_ok && directOn.m_errorCode == "CUA_NOT_READY");
        expect(m->state() == CLFComputerUseState::Faulted);
        expect(m.backend->startCalls() == 1);

        m.backend->blockStart(false);
        m.backend->releaseStart();
        const auto genBefore = m->snapshot().m_generation;
        const auto off = m->requestOff();
        expect(off.m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        expect(m->snapshot().m_generation == genBefore + 1u);
        expect(m.backend->shutdownCalls() == 1);

        m.backend->setStartResult(CLFCuaBackendStartResult{true, "fake-helper-2", true, "", ""});
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m->helperVersion() == "fake-helper-2");
        expect(m->sessionLocked());
        expect(m.backend->startCalls() == 2);
    };

    "MG-17：Starting 时立即 off→Stopping→Disabled；旧 generation hello 晚成功被忽略、不武装不复 Ready"_test = [] {
        ManagerFixture m;
        m.backend->blockStart(true);
        expect(m->on().m_ok);
        expect(m.backend->waitStartEntered());
        expect(m->snapshot().m_generation == 1u);
        const auto off = m->requestOff(); // shutdown 默认立即成功
        expect(off.m_ok);
        expect(m->snapshot().m_generation == 2u);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        const auto revAtDisabled = m->snapshot().m_revision;
        m.backend->releaseStart(); // 迟到的 gen1 hello success
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        expect(m->state() == CLFComputerUseState::Disabled);
        expect(m->helperVersion().empty());
        expect(m->snapshot().m_generation == 2u);
        expect(m->snapshot().m_revision == revAtDisabled);
    };

    "MG-15：状态发布快照 revision 单调、状态序列正确；回调在状态锁外可重入查询，旧 revision 不覆盖新"_test = [] {
        ManagerFixture m;
        std::mutex listMu;
        std::vector<CLFComputerUseUiSnapshot> seen;
        std::atomic<int> callbackEntered{0};
        m->setUiListener([&](const CLFComputerUseUiSnapshot& snapshot) {
            ++callbackEntered;
            // 若回调持 Manager 状态锁，这里查询会死锁。
            (void)m->state();
            (void)m->snapshot();
            expect(snapshot.m_generation <= 3u);
            expect(snapshot.m_revision > 0u);
            std::lock_guard<std::mutex> lk(listMu);
            seen.push_back(snapshot);
        });
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        expect(m->requestOff().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        std::vector<CLFComputerUseUiSnapshot> snapshots;
        {
            std::lock_guard<std::mutex> lk(listMu);
            snapshots = seen;
        }
        expect(callbackEntered.load() >= 4);
        std::uint64_t lastRevision = 0;
        std::vector<CLFComputerUseState> states;
        for (const auto& s : snapshots) {
            expect(s.m_revision > lastRevision);
            lastRevision = s.m_revision;
            if (states.empty() || states.back() != s.m_state) states.push_back(s.m_state);
        }
        expect(states.size() == 4u);
        if (states.size() == 4u) {
            expect(states[0] == CLFComputerUseState::Starting);
            expect(states[1] == CLFComputerUseState::Ready);
            expect(states[2] == CLFComputerUseState::Stopping);
            expect(states[3] == CLFComputerUseState::Disabled);
        }
        expect(m->snapshot().m_revision == lastRevision);
    };

    "MG-03：shutdown 失败→Stopping 后 Faulted；再次 off 重试成功→Disabled"_test = [] {
        ManagerFixture m;
        expect(m->on().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Ready; }));
        m.backend->setShutdownResult(CLFCuaBackendShutdownResult{false, "CUA_TIMEOUT", "shutdown ack timeout"});
        expect(m->requestOff().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Faulted; }));
        expect(m->snapshot().m_reasonCode == "CUA_TIMEOUT");
        expect(m.backend->shutdownCalls() == 1);
        m.backend->setShutdownResult(CLFCuaBackendShutdownResult{true, "", ""});
        expect(m->requestOff().m_ok);
        expect(eventually([&] { return m->state() == CLFComputerUseState::Disabled; }));
        expect(m.backend->shutdownCalls() == 2);
        expect(m->on().m_ok);
    };
};

int main() {}
