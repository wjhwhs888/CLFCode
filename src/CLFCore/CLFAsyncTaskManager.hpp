// CLFAsyncTaskManager.hpp — B1 共享异步任务底座（设计-共享异步任务底座与后台 shell）
//
// 职责：任务登记/稳定 id/终态恰一次/线程安全完成队列/wake 回调/取消受理/
// 有界 join/回收/等待语义。不依赖 tools/TUI/插件；消费者以 CLFAsyncTaskResult
// 派生类携带自己的结果（后台 shell 为 CLFBackgroundShellResult）。
//
// 关键顺序：ctx.finish() 预留终态(Finishing) → 解锁调用 m_onTerminal（持久化）
// → 公开终态/入完成队列 → 解锁调用 wake。Cancelled 不进入完成队列、不唤醒。
// m_onTerminal / m_onLaunched 钩子内不得重入本 manager（只做落盘/warn）。
//
// example:
//   CLFAsyncTaskManager tasks(4);
//   CLFAsyncTaskSpec spec; spec.m_kind="background_command"; spec.m_label="build";
//   spec.m_work=[](CLFAsyncTaskContext& ctx){ ctx.finish(CLFAsyncTaskStatus::Completed,"exit 0",{}); };
//   std::string id, err; bool ok=tasks.launch(spec,id,err);

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace CLF::CLFCore {

enum class CLFAsyncTaskStatus { Running, Completed, Failed, Cancelled };

const char* clfAsyncTaskStatusToString(CLFAsyncTaskStatus status);
bool clfAsyncTaskStatusFromString(const std::string& text, CLFAsyncTaskStatus& out);

struct CLFAsyncTaskInfo {
    std::string m_taskId;                 // <prefix>-<8 lowercase hex>
    std::string m_kind;                   // "background_command" / 后续 "subagent"
    std::string m_label;                  // 消费者净化后的短展示名
    CLFAsyncTaskStatus m_status = CLFAsyncTaskStatus::Running;
    std::chrono::steady_clock::time_point m_startedAt{};
    std::chrono::steady_clock::time_point m_endedAt{};   // 仅终态有意义
    long long m_durationMs = 0;           // 仅终态有意义
    std::string m_detail;                 // 终态摘要（"exit 0"/"timeout after Ns"/…）
};

class CLFAsyncTaskResult {
public:
    virtual ~CLFAsyncTaskResult() = default;
};

struct CLFAsyncTaskCompletion {
    CLFAsyncTaskInfo m_info;
    std::shared_ptr<const CLFAsyncTaskResult> m_result;
};

struct CLFAsyncTaskState;   // 内部状态（定义在 .cpp）

class CLFAsyncTaskManager;

class CLFAsyncTaskContext {
public:
    const std::string& taskId() const;
    bool cancelRequested() const;
    std::string cancelSource() const;
    // 可选取消回调（锁外调用；若已请求取消则立即锁外调用一次）。
    void setCancelHandler(std::function<void()> handler);
    // CAS 终态：仅第一次合法状态生效。若此前已请求取消则强制 Cancelled。
    // status=Running 无效。Cancelled 不入完成队列/不唤醒；Completed/Failed 入队一次。
    bool finish(CLFAsyncTaskStatus status, std::string detail,
                std::shared_ptr<const CLFAsyncTaskResult> result = {});

private:
    friend class CLFAsyncTaskManager;
    CLFAsyncTaskContext(CLFAsyncTaskManager* manager, std::shared_ptr<CLFAsyncTaskState> state);
    CLFAsyncTaskManager* m_manager = nullptr;
    std::shared_ptr<CLFAsyncTaskState> m_state;
};

struct CLFAsyncTaskSpec {
    std::string m_kind;
    std::string m_label;
    std::string m_idPrefix = "job";
    std::function<void(CLFAsyncTaskContext&)> m_work;
    std::function<void(const CLFAsyncTaskInfo&)> m_onLaunched;                 // 起线程前同步（落 launch）
    std::function<void(const CLFAsyncTaskInfo&, const CLFAsyncTaskResult*)> m_onTerminal; // 终态落盘先于入队/唤醒
};

class CLFAsyncTaskManager {
public:
    explicit CLFAsyncTaskManager(std::size_t maxActive = 4);
    ~CLFAsyncTaskManager();
    CLFAsyncTaskManager(const CLFAsyncTaskManager&) = delete;
    CLFAsyncTaskManager& operator=(const CLFAsyncTaskManager&) = delete;

    bool launch(const CLFAsyncTaskSpec& spec, std::string& outTaskId, std::string& outError);
    std::vector<CLFAsyncTaskCompletion> takeCompletions();   // 只搬队列，绝不 join
    bool hasCompletions() const;
    std::vector<CLFAsyncTaskInfo> listTasks() const;         // 仅未终态（Running/Finishing，对外仍 Running）
    int activeCount() const;                                 // 仅未终态：Running + Finishing 预留
    bool hasPendingWork() const;                             // activeCount()>0 || hasCompletions()
    void waitForIdle();                                      // activeCount()==0；每 5s 记一次等待日志
    bool cancel(const std::string& taskId, const char* source = "kill");
    int cancelAll(const char* source = "kill");
    void cancelAllAndJoin(const char* source = "kill");      // 取消后锁外 join 全部；join 后清表/完成队列
    void discardCompletions();
    void setWakeCallback(std::function<void()> cb);          // 可空；锁内 copy、锁外调用、异常隔离
    // 只读活动观察钩子（可空）：launch 成功 / 任务终态落定后，在管理锁外调用；
    // 仅作 dirty/发布快照提示，不传状态、不参与任务语义、异常隔离。
    void setActivityChangedCallback(std::function<void()> cb);
    void setMaxActive(std::size_t n);                        // 0 视为 1；只影响后续 launch

private:
    friend class CLFAsyncTaskContext;

    bool finishTask(const std::shared_ptr<CLFAsyncTaskState>& state,
                    CLFAsyncTaskStatus status, std::string detail,
                    std::shared_ptr<const CLFAsyncTaskResult> result);
    void setCancelHandlerFor(const std::shared_ptr<CLFAsyncTaskState>& state,
                             std::function<void()> handler);
    void runTask(const std::shared_ptr<CLFAsyncTaskState>& state);
    void reapFinished();
    std::string allocateIdLocked(const std::string& prefix);

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::size_t m_maxActive = 4;
    std::map<std::string, std::shared_ptr<CLFAsyncTaskState>> m_tasks;
    std::vector<CLFAsyncTaskCompletion> m_completions;
    std::function<void()> m_wakeCallback;
    std::function<void()> m_activityChangedCallback;
};

} // namespace CLF::CLFCore
