// CLFComputerUseManager.cpp — CUA Manager 生命周期/gate 首切片（C-high）

#include "CLFCore/CLFComputerUseManager.hpp"

#include <exception>
#include <utility>

namespace CLF::CLFCore {

CLFComputerUseManager::CLFComputerUseManager(std::shared_ptr<ICLFCuaBackend> backend,
                                             std::shared_ptr<CLF::CLFCua::ICLFCuaClock> clock)
    : m_backend(std::move(backend)), m_clock(std::move(clock)) {
    if (!m_clock) m_clock = std::make_shared<CLF::CLFCua::CLFCuaSteadyClock>();
    m_lastSnapshot = CLFComputerUseUiSnapshot{};
}

CLFComputerUseManager::~CLFComputerUseManager() {
    (void)requestOff();
    std::vector<std::thread> workers;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        workers.swap(m_workers);
    }
    for (auto& worker : workers) {
        if (worker.joinable()) worker.join();
    }
}

void CLFComputerUseManager::setMasterEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_masterEnabled = enabled;
}

void CLFComputerUseManager::setModelVisionCapable(bool capable) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_modelVisionCapable = capable;
}

void CLFComputerUseManager::setVisionEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_visionEnabled = enabled;
}

void CLFComputerUseManager::setHelperPresent(bool present) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_helperPresent = present;
}

CLFComputerUseUiSnapshot CLFComputerUseManager::publishLocked() {
    m_lastSnapshot.m_state = m_state;
    m_lastSnapshot.m_generation = m_generation;
    m_lastSnapshot.m_reasonCode = m_reasonCode;
    m_lastSnapshot.m_observationState = m_observationState;
    m_lastSnapshot.m_deniedCount = m_deniedCount;
    m_lastSnapshot.m_revision = ++m_revision;
    return m_lastSnapshot;
}

void CLFComputerUseManager::deliver(const CLFComputerUseUiSnapshot& snapshot) {
    // 回调不持状态锁；回调串行化并丢弃已过时的旧 revision，避免并发旧回调覆盖新快照。
    std::lock_guard<std::mutex> callbackLock(m_callbackMu);
    if (snapshot.m_revision <= m_lastDeliveredRevision) return;
    m_lastDeliveredRevision = snapshot.m_revision;
    if (m_listener) m_listener(snapshot);
}

void CLFComputerUseManager::setUiListener(std::function<void(const CLFComputerUseUiSnapshot&)> listener) {
    std::lock_guard<std::mutex> lock(m_callbackMu);
    m_listener = std::move(listener);
}

CLFComputerUseOperationResult CLFComputerUseManager::on() {
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_state != CLFComputerUseState::Disabled) {
        return CLFComputerUseOperationResult{false, "CUA_NOT_READY",
                                             "computer use is not disabled; request /computer off first"};
    }
    auto reject = [&](const char* code, const char* message) {
        m_reasonCode = code;
        m_reasonMessage = message;
        const auto snapshot = publishLocked();
        lock.unlock();
        deliver(snapshot);
        return CLFComputerUseOperationResult{false, code, message};
    };
    if (!m_masterEnabled) return reject("CUA_DISABLED", "computer_use.enabled is false");
    if (!m_modelVisionCapable) return reject("CUA_MODEL_UNSUPPORTED", "current model is not vision capable");
    if (!m_visionEnabled) return reject("CUA_VISION_OFF", "image input is off; run /vision on first");
    if (!m_helperPresent) return reject("CUA_UNSUPPORTED", "CLFCuaHelper.exe is missing beside the executable");
    if (!m_backend) return reject("CUA_UNSUPPORTED", "CUA backend is not configured");

    m_state = CLFComputerUseState::Starting;
    ++m_generation;
    m_reasonCode.clear();
    m_reasonMessage.clear();
    m_observationState = CLFComputerUseObservationState::Closed;
    m_deniedCount = 0;
    m_helperVersion.clear();
    m_sessionLocked = false;
    const auto snapshot = publishLocked();
    const std::uint64_t generation = m_generation;
    try {
        m_workers.emplace_back([this, generation] { runStart(generation); });
    } catch (...) {
        m_state = CLFComputerUseState::Faulted;
        m_reasonCode = "CUA_HELPER_CRASHED";
        m_reasonMessage = "failed to start manager worker";
        const auto failed = publishLocked();
        lock.unlock();
        deliver(failed);
        return CLFComputerUseOperationResult{false, m_reasonCode, m_reasonMessage};
    }
    lock.unlock();
    deliver(snapshot);
    return CLFComputerUseOperationResult{true, "", ""};
}

CLFComputerUseOperationResult CLFComputerUseManager::requestOff() {
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_state == CLFComputerUseState::Disabled || m_state == CLFComputerUseState::Stopping) {
        return CLFComputerUseOperationResult{true, "", ""};
    }
    m_state = CLFComputerUseState::Stopping;
    ++m_generation;
    m_reasonCode.clear();
    m_reasonMessage.clear();
    m_observationState = CLFComputerUseObservationState::Closed;
    m_deniedCount = 0;
    const auto snapshot = publishLocked();
    const std::uint64_t generation = m_generation;
    try {
        m_workers.emplace_back([this, generation] { runStop(generation); });
    } catch (...) {
        m_state = CLFComputerUseState::Faulted;
        m_reasonCode = "CUA_TIMEOUT";
        m_reasonMessage = "failed to start shutdown worker";
        const auto failed = publishLocked();
        lock.unlock();
        deliver(failed);
        return CLFComputerUseOperationResult{false, m_reasonCode, m_reasonMessage};
    }
    lock.unlock();
    deliver(snapshot);
    return CLFComputerUseOperationResult{true, "", ""};
}

void CLFComputerUseManager::runStart(std::uint64_t generation) {
    CLFCuaBackendStartResult result;
    try {
        result = m_backend ? m_backend->start()
                           : CLFCuaBackendStartResult{false, "", false, "CUA_UNSUPPORTED", "backend missing"};
    } catch (const std::exception& e) {
        result = CLFCuaBackendStartResult{false, "", false, "CUA_HELPER_CRASHED", e.what()};
    } catch (...) {
        result = CLFCuaBackendStartResult{false, "", false, "CUA_HELPER_CRASHED", "backend exception"};
    }
    CLFComputerUseUiSnapshot snapshot;
    bool publish = false;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state != CLFComputerUseState::Starting || m_generation != generation) return;
        if (result.m_ok) {
            m_state = CLFComputerUseState::Ready;
            m_helperVersion = result.m_helperVersion;
            m_sessionLocked = result.m_sessionLocked;
            m_reasonCode.clear();
            m_reasonMessage.clear();
        } else {
            m_state = CLFComputerUseState::Faulted;
            m_reasonCode = result.m_errorCode.empty() ? "CUA_HELPER_CRASHED" : result.m_errorCode;
            m_reasonMessage = result.m_error;
            m_observationState = CLFComputerUseObservationState::Closed;
        }
        snapshot = publishLocked();
        publish = true;
    }
    if (publish) deliver(snapshot);
}

void CLFComputerUseManager::runStop(std::uint64_t generation) {
    CLFCuaBackendShutdownResult result;
    try {
        result = m_backend ? m_backend->shutdown()
                           : CLFCuaBackendShutdownResult{false, "CUA_UNSUPPORTED", "backend missing"};
    } catch (const std::exception& e) {
        result = CLFCuaBackendShutdownResult{false, "CUA_TIMEOUT", e.what()};
    } catch (...) {
        result = CLFCuaBackendShutdownResult{false, "CUA_TIMEOUT", "backend exception"};
    }
    CLFComputerUseUiSnapshot snapshot;
    bool publish = false;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state != CLFComputerUseState::Stopping || m_generation != generation) return;
        if (result.m_ok) {
            m_state = CLFComputerUseState::Disabled;
            m_helperVersion.clear();
            m_sessionLocked = false;
            m_reasonCode.clear();
            m_reasonMessage.clear();
        } else {
            m_state = CLFComputerUseState::Faulted;
            m_reasonCode = result.m_errorCode.empty() ? "CUA_TIMEOUT" : result.m_errorCode;
            m_reasonMessage = result.m_error;
        }
        m_observationState = CLFComputerUseObservationState::Closed;
        snapshot = publishLocked();
        publish = true;
    }
    if (publish) deliver(snapshot);
}

CLFComputerUseState CLFComputerUseManager::state() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_state;
}

CLFComputerUseUiSnapshot CLFComputerUseManager::snapshot() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_lastSnapshot;
}

std::string CLFComputerUseManager::helperVersion() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_helperVersion;
}

bool CLFComputerUseManager::sessionLocked() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_sessionLocked;
}

} // namespace CLF::CLFCore
