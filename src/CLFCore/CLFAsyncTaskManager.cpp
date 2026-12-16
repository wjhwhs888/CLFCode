// CLFAsyncTaskManager.cpp — B1 共享异步任务底座实现

#include "CLFCore/CLFAsyncTaskManager.hpp"
#include "CLFCore/CLFLogger.hpp"

#include <cctype>
#include <cstdio>
#include <random>
#include <utility>

namespace CLF::CLFCore {

struct CLFAsyncTaskState {
    enum class Phase { Running, Finishing, Terminal };

    CLFAsyncTaskInfo m_info;
    std::function<void(CLFAsyncTaskContext&)> m_work;
    std::function<void(const CLFAsyncTaskInfo&)> m_onLaunched;
    std::function<void(const CLFAsyncTaskInfo&, const CLFAsyncTaskResult*)> m_onTerminal;
    std::atomic<bool> m_cancelRequested{false};
    std::string m_cancelSource;             // guarded by manager mutex
    std::function<void()> m_cancelHandler;  // guarded by manager mutex
    bool m_cancelHandlerFired = false;      // guarded by manager mutex
    Phase m_phase = Phase::Running;         // guarded by manager mutex
    std::shared_ptr<const CLFAsyncTaskResult> m_finalResult;
    std::thread m_thread;
    std::atomic<bool> m_done{false};
};

namespace {

std::size_t countActiveLocked(const std::map<std::string, std::shared_ptr<CLFAsyncTaskState>>& tasks) {
    std::size_t n = 0;
    for (const auto& kv : tasks) {
        if (kv.second->m_phase != CLFAsyncTaskState::Phase::Terminal) ++n;
    }
    return n;
}

void logWarn(const std::string& message) {
    try {
        CLFLogger::instance().warn(message);
    } catch (...) {}
}

template <typename Fn>
void invokeIsolated(Fn& fn, const char* what) {
    if (!fn) return;
    try {
        fn();
    } catch (const std::exception& e) {
        logWarn(std::string("[AsyncTask] ") + what + " threw: " + e.what());
    } catch (...) {
        logWarn(std::string("[AsyncTask] ") + what + " threw unknown exception");
    }
}

} // namespace

const char* clfAsyncTaskStatusToString(CLFAsyncTaskStatus status) {
    switch (status) {
    case CLFAsyncTaskStatus::Running:   return "running";
    case CLFAsyncTaskStatus::Completed: return "completed";
    case CLFAsyncTaskStatus::Failed:    return "failed";
    case CLFAsyncTaskStatus::Cancelled: return "cancelled";
    }
    return "unknown";
}

bool clfAsyncTaskStatusFromString(const std::string& text, CLFAsyncTaskStatus& out) {
    if (text == "running")   { out = CLFAsyncTaskStatus::Running; return true; }
    if (text == "completed") { out = CLFAsyncTaskStatus::Completed; return true; }
    if (text == "failed")    { out = CLFAsyncTaskStatus::Failed; return true; }
    if (text == "cancelled") { out = CLFAsyncTaskStatus::Cancelled; return true; }
    return false;
}

// ============================================================================
// CLFAsyncTaskContext
// ============================================================================

CLFAsyncTaskContext::CLFAsyncTaskContext(CLFAsyncTaskManager* manager,
                                         std::shared_ptr<CLFAsyncTaskState> state)
    : m_manager(manager), m_state(std::move(state)) {}

const std::string& CLFAsyncTaskContext::taskId() const {
    return m_state->m_info.m_taskId;
}

bool CLFAsyncTaskContext::cancelRequested() const {
    return m_state->m_cancelRequested.load(std::memory_order_acquire);
}

std::string CLFAsyncTaskContext::cancelSource() const {
    if (!m_manager) return {};
    std::lock_guard<std::mutex> lk(m_manager->m_mutex);
    return m_state->m_cancelSource;
}

void CLFAsyncTaskContext::setCancelHandler(std::function<void()> handler) {
    if (m_manager) m_manager->setCancelHandlerFor(m_state, std::move(handler));
}

bool CLFAsyncTaskContext::finish(CLFAsyncTaskStatus status, std::string detail,
                                 std::shared_ptr<const CLFAsyncTaskResult> result) {
    if (!m_manager) return false;
    return m_manager->finishTask(m_state, status, std::move(detail), std::move(result));
}

// ============================================================================
// CLFAsyncTaskManager
// ============================================================================

CLFAsyncTaskManager::CLFAsyncTaskManager(std::size_t maxActive)
    : m_maxActive(maxActive == 0 ? 1 : maxActive) {}

CLFAsyncTaskManager::~CLFAsyncTaskManager() {
    cancelAllAndJoin("exit");
}

std::string CLFAsyncTaskManager::allocateIdLocked(const std::string& prefix) {
    std::string clean;
    for (char c : prefix) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) || c == '_') {
            clean.push_back(static_cast<char>(std::tolower(uc)));
        }
        if (clean.size() >= 16) break;
    }
    if (clean.empty()) clean = "task";
    static std::atomic<unsigned long long> counter{0};
    for (int attempt = 0; attempt < 128; ++attempt) {
        unsigned int value = 0;
        try {
            std::random_device rd;
            value = rd();
        } catch (...) {
            value = 0;
        }
        if (value == 0) {
            value = static_cast<unsigned int>(
                (counter.fetch_add(1, std::memory_order_relaxed) * 2654435761u) ^ 0x9e3779b9u);
        }
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%08x", value);
        std::string id = clean + "-" + hex;
        if (m_tasks.find(id) == m_tasks.end()) return id;
    }
    // 极端兜底：计数器确定性补齐（仍满足格式）
    for (unsigned long long n = 1;; ++n) {
        char hex[32];
        std::snprintf(hex, sizeof(hex), "%08llx", (n * 2654435761ull) & 0xffffffffull);
        std::string id = clean + "-" + hex;
        if (m_tasks.find(id) == m_tasks.end()) return id;
    }
}

void CLFAsyncTaskManager::reapFinished() {
    std::vector<std::shared_ptr<CLFAsyncTaskState>> ready;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (auto it = m_tasks.begin(); it != m_tasks.end();) {
            const auto& st = it->second;
            if (st->m_phase == CLFAsyncTaskState::Phase::Terminal && st->m_done.load()) {
                ready.push_back(st);
                it = m_tasks.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& st : ready) {
        if (st->m_thread.joinable()) st->m_thread.join();
    }
}

bool CLFAsyncTaskManager::finishTask(const std::shared_ptr<CLFAsyncTaskState>& state,
                                     CLFAsyncTaskStatus status, std::string detail,
                                     std::shared_ptr<const CLFAsyncTaskResult> result) {
    if (status == CLFAsyncTaskStatus::Running) return false;

    std::function<void(const CLFAsyncTaskInfo&, const CLFAsyncTaskResult*)> onTerminal;
    std::function<void()> wake;
    std::function<void()> activityChanged;
    CLFAsyncTaskStatus finalStatus = status;
    {
        std::unique_lock<std::mutex> lk(m_mutex);
        if (state->m_phase != CLFAsyncTaskState::Phase::Running) return false;
        // 预留终态：此后 cancel 返回 false，对外仍计 active，直到持久化钩子完成。
        state->m_phase = CLFAsyncTaskState::Phase::Finishing;
        finalStatus = state->m_cancelRequested.load(std::memory_order_acquire)
            ? CLFAsyncTaskStatus::Cancelled : status;
        if (finalStatus == CLFAsyncTaskStatus::Cancelled) {
            const std::string src = state->m_cancelSource;
            detail = src.empty() ? "cancelled" : ("cancelled(" + src + ")");
        }
        const auto now = std::chrono::steady_clock::now();
        CLFAsyncTaskInfo snapshot = state->m_info;
        snapshot.m_status = finalStatus;
        snapshot.m_endedAt = now;
        snapshot.m_durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - state->m_info.m_startedAt).count();
        snapshot.m_detail = detail;
        state->m_finalResult = result;
        onTerminal = state->m_onTerminal;

        lk.unlock();
        if (onTerminal) {
            try {
                onTerminal(snapshot, result.get());
            } catch (const std::exception& e) {
                logWarn(std::string("[AsyncTask] terminal hook threw: ") + e.what());
            } catch (...) {
                logWarn("[AsyncTask] terminal hook threw unknown exception");
            }
        }

        lk.lock();
        state->m_info = std::move(snapshot);
        state->m_phase = CLFAsyncTaskState::Phase::Terminal;
        if (finalStatus != CLFAsyncTaskStatus::Cancelled) {
            m_completions.push_back(CLFAsyncTaskCompletion{state->m_info, result});
            wake = m_wakeCallback;
        }
        activityChanged = m_activityChangedCallback;
        m_cv.notify_all();
        lk.unlock();
    }
    if (activityChanged) invokeIsolated(activityChanged, "activity changed callback");
    if (wake) invokeIsolated(wake, "wake callback");
    return true;
}

void CLFAsyncTaskManager::setCancelHandlerFor(const std::shared_ptr<CLFAsyncTaskState>& state,
                                              std::function<void()> handler) {
    std::function<void()> callNow;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        state->m_cancelHandler = handler;
        if (state->m_cancelRequested.load(std::memory_order_acquire) &&
            !state->m_cancelHandlerFired && state->m_cancelHandler) {
            state->m_cancelHandlerFired = true;
            callNow = state->m_cancelHandler;
        }
    }
    if (callNow) invokeIsolated(callNow, "cancel handler");
}

void CLFAsyncTaskManager::runTask(const std::shared_ptr<CLFAsyncTaskState>& state) {
    CLFAsyncTaskContext ctx(this, state);
    try {
        state->m_work(ctx);
    } catch (const std::exception& e) {
        ctx.finish(CLFAsyncTaskStatus::Failed, std::string("exception: ") + e.what(), {});
    } catch (...) {
        ctx.finish(CLFAsyncTaskStatus::Failed, "exception: unknown", {});
    }
    // work 正常返回但从未 finish：包装兜底 Failed（已终态时返回 false，无副作用）。
    ctx.finish(CLFAsyncTaskStatus::Failed, "task ended without terminal state", {});
    state->m_done.store(true, std::memory_order_release);
    m_cv.notify_all();
}

bool CLFAsyncTaskManager::launch(const CLFAsyncTaskSpec& spec,
                                 std::string& outTaskId, std::string& outError) {
    outTaskId.clear();
    outError.clear();
    if (!spec.m_work) {
        outError = "task work is empty";
        return false;
    }
    reapFinished();

    auto state = std::make_shared<CLFAsyncTaskState>();
    state->m_work = spec.m_work;
    state->m_onLaunched = spec.m_onLaunched;
    state->m_onTerminal = spec.m_onTerminal;
    std::string id;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (countActiveLocked(m_tasks) >= m_maxActive) {
            outError = "max active tasks reached (" + std::to_string(m_maxActive) + ")";
            return false;
        }
        id = allocateIdLocked(spec.m_idPrefix);
        state->m_info.m_taskId = id;
        state->m_info.m_kind = spec.m_kind;
        state->m_info.m_label = spec.m_label;
        state->m_info.m_status = CLFAsyncTaskStatus::Running;
        state->m_info.m_startedAt = std::chrono::steady_clock::now();
        m_tasks.emplace(id, state);
    }
    outTaskId = id;

    if (state->m_onLaunched) {
        try {
            state->m_onLaunched(state->m_info);
        } catch (const std::exception& e) {
            logWarn(std::string("[AsyncTask] launch hook threw: ") + e.what());
        } catch (...) {
            logWarn("[AsyncTask] launch hook threw unknown exception");
        }
    }

    try {
        state->m_thread = std::thread([this, state] { runTask(state); });
    } catch (const std::exception& e) {
        outTaskId.clear();
        outError = std::string("failed to start worker thread: ") + e.what();
        CLFAsyncTaskInfo snapshot;
        std::function<void(const CLFAsyncTaskInfo&, const CLFAsyncTaskResult*)> onTerminal;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_tasks.find(id);
            if (it != m_tasks.end()) m_tasks.erase(it);
            state->m_phase = CLFAsyncTaskState::Phase::Terminal;
            state->m_info.m_status = CLFAsyncTaskStatus::Failed;
            state->m_info.m_detail = outError;
            state->m_info.m_endedAt = std::chrono::steady_clock::now();
            state->m_info.m_durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                state->m_info.m_endedAt - state->m_info.m_startedAt).count();
            snapshot = state->m_info;
            onTerminal = state->m_onTerminal;
            state->m_done.store(true, std::memory_order_release);
        }
        if (onTerminal) {
            try { onTerminal(snapshot, nullptr); } catch (...) {}
        }
        std::function<void()> activityChanged;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            activityChanged = m_activityChangedCallback;
        }
        if (activityChanged) invokeIsolated(activityChanged, "activity changed callback");
        m_cv.notify_all();
        return false;
    }
    // 线程已启动：在管理锁外通知只读活动观察者（它可无阻塞地拉取小快照）。
    std::function<void()> activityChanged;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        activityChanged = m_activityChangedCallback;
    }
    if (activityChanged) invokeIsolated(activityChanged, "activity changed callback");
    return true;
}

std::vector<CLFAsyncTaskCompletion> CLFAsyncTaskManager::takeCompletions() {
    std::vector<CLFAsyncTaskCompletion> out;
    std::lock_guard<std::mutex> lk(m_mutex);
    out.swap(m_completions);
    return out;
}

bool CLFAsyncTaskManager::hasCompletions() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return !m_completions.empty();
}

std::vector<CLFAsyncTaskInfo> CLFAsyncTaskManager::listTasks() const {
    std::vector<CLFAsyncTaskInfo> out;
    std::lock_guard<std::mutex> lk(m_mutex);
    for (const auto& kv : m_tasks) {
        if (kv.second->m_phase != CLFAsyncTaskState::Phase::Terminal) {
            out.push_back(kv.second->m_info);
        }
    }
    return out;
}

int CLFAsyncTaskManager::activeCount() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return static_cast<int>(countActiveLocked(m_tasks));
}

bool CLFAsyncTaskManager::hasPendingWork() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return countActiveLocked(m_tasks) > 0 || !m_completions.empty();
}

void CLFAsyncTaskManager::waitForIdle() {
    std::unique_lock<std::mutex> lk(m_mutex);
    auto nextLog = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (countActiveLocked(m_tasks) > 0) {
        const auto status = m_cv.wait_until(lk, nextLog);
        if (status == std::cv_status::timeout && countActiveLocked(m_tasks) > 0) {
            lk.unlock();
            logWarn("[AsyncTask] waitForIdle still waiting for active tasks");
            lk.lock();
            nextLog = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        }
    }
}

bool CLFAsyncTaskManager::cancel(const std::string& taskId, const char* source) {
    std::function<void()> handler;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_tasks.find(taskId);
        if (it == m_tasks.end()) return false;
        const auto& st = it->second;
        if (st->m_phase != CLFAsyncTaskState::Phase::Running) return false;
        bool expected = false;
        if (!st->m_cancelRequested.compare_exchange_strong(expected, true,
                                                           std::memory_order_acq_rel)) {
            return false;   // 已请求过（幂等，不重复回调）
        }
        st->m_cancelSource = (source && source[0]) ? std::string(source) : std::string("kill");
        if (st->m_cancelHandler && !st->m_cancelHandlerFired) {
            st->m_cancelHandlerFired = true;
            handler = st->m_cancelHandler;
        }
    }
    if (handler) invokeIsolated(handler, "cancel handler");
    return true;
}

int CLFAsyncTaskManager::cancelAll(const char* source) {
    std::vector<std::string> ids;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        ids.reserve(m_tasks.size());
        for (const auto& kv : m_tasks) ids.push_back(kv.first);
    }
    int count = 0;
    for (const auto& id : ids) {
        if (cancel(id, source)) ++count;
    }
    return count;
}

void CLFAsyncTaskManager::cancelAllAndJoin(const char* source) {
    cancelAll(source);

    std::vector<std::shared_ptr<CLFAsyncTaskState>> states;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (const auto& kv : m_tasks) states.push_back(kv.second);
    }
    auto nextWarn = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    for (auto& st : states) {
        while (!st->m_done.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lk(m_mutex);
            m_cv.wait_for(lk, std::chrono::milliseconds(200));
            lk.unlock();
            if (!st->m_done.load(std::memory_order_acquire) &&
                std::chrono::steady_clock::now() >= nextWarn) {
                logWarn("[AsyncTask] cancelAllAndJoin still waiting for a worker thread");
                nextWarn = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            }
        }
        if (st->m_thread.joinable()) st->m_thread.join();
    }
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (const auto& st : states) {
            m_tasks.erase(st->m_info.m_taskId);
        }
        m_completions.clear();
    }
    m_cv.notify_all();
}

void CLFAsyncTaskManager::discardCompletions() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_completions.clear();
}

void CLFAsyncTaskManager::setWakeCallback(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_wakeCallback = std::move(cb);
}

void CLFAsyncTaskManager::setActivityChangedCallback(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_activityChangedCallback = std::move(cb);
}

void CLFAsyncTaskManager::setMaxActive(std::size_t n) {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_maxActive = n == 0 ? 1 : n;
}

} // namespace CLF::CLFCore
