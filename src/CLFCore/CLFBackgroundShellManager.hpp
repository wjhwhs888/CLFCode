// CLFBackgroundShellManager.hpp — B2 后台 shell 第一消费者（设计 §三～§七）
//
// 组合 CLFAsyncTaskManager：每次 launch 起一个受管 worker，worker 复用现有
// CLFProcessRunner::run（Job Object 杀树/输出限额/取消轮询），不 detach。
// 完成/失败入完成队列并 wake；用户取消（Cancelled）不通知、不唤醒。
// 落盘：启动时捕获父会话文件；launch/finish 行先写盘，再入队/唤醒。

#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "CLFCore/CLFAsyncTaskManager.hpp"
#include "CLFTypes/CLFActivity.hpp"
#include "CLFTypes/CLFTypes.hpp"
#include "CLFTypes/CLFProcessRunner.hpp"

namespace CLF::CLFCore {

struct CLFBackgroundShellOptions {
    std::size_t m_maxActive = 4;             // clamp [1,16]
    bool        m_autoWake = true;
    int         m_maxRuntimeSec = 0;         // 0 = 不自动超时；1..3600
    std::size_t m_maxOutputBytes = 256 * 1024; // 每流；clamp [4KiB,1MiB]
    std::size_t m_noticeMaxChars = 4000;     // 通知正文上限；clamp [256,32768]
};

struct CLFBackgroundShellResult final : CLFAsyncTaskResult {
    std::string m_command;
    std::string m_cwd;
    int         m_exitCode = -1;
    bool        m_timedOut = false;
    bool        m_interrupted = false;
    bool        m_launchFailed = false;
    bool        m_truncated = false;
    std::string m_errorKind;
    std::string m_stdout;
    std::string m_stderr;
};

struct CLFBackgroundShellCompletion {
    CLFAsyncTaskInfo m_info;
    std::shared_ptr<const CLFBackgroundShellResult> m_result;  // 可空（内部异常兜底）
};

using CLFBackgroundRunner = std::function<CLFExecResult(const CLFExecSpec&,
                                                        const std::function<bool()>&)>;

// 纯函数（可单测）
std::string makeBackgroundJobLabel(const std::string& command, std::size_t maxChars = 40);
std::string formatBackgroundJobNotice(const CLFBackgroundShellCompletion& completion,
                                      std::size_t maxChars = 4000);
CLFBackgroundShellOptions backgroundShellOptionsFromConfig(const CLFAgentConfig& config);

class CLFBackgroundShellManager : public CLF::CLFTypes::ICLFActivitySource {
public:
    explicit CLFBackgroundShellManager(const CLFBackgroundShellOptions& options = {});
    CLFBackgroundShellManager(const CLFBackgroundShellOptions& options, CLFBackgroundRunner runner);
    ~CLFBackgroundShellManager();
    CLFBackgroundShellManager(const CLFBackgroundShellManager&) = delete;
    CLFBackgroundShellManager& operator=(const CLFBackgroundShellManager&) = delete;

    bool launch(const std::string& command, const std::string& cwdUtf8,
                std::string& outTaskId, std::string& outError);
    std::vector<CLFBackgroundShellCompletion> takeCompletions();
    std::vector<CLFAsyncTaskInfo> listTasks() const;
    int activeCount() const;
    // V2a 只读 ActivitySource（§13.5）：active-only 原子快照；BackgroundJob/Running，
    // 无 observer 进度。新 Manager 新 epoch；launch/终态回调锁外发布与通知。
    std::shared_ptr<const CLF::CLFTypes::CLFActivitySnapshot> current() const override;
    void setActivityChangedNotifier(std::function<void()> cb);
    bool hasPendingWork() const;
    bool hasCompletions() const;
    void waitForIdle();
    bool cancel(const std::string& taskId, const char* source = "kill");
    int cancelAll(const char* source = "kill");
    void cancelAllAndJoin(const char* source = "kill");
    void discardCompletions();
    void setWakeCallback(std::function<void()> cb);
    void setAutoWake(bool on);
    bool autoWake() const;
    void setSessionFileGetter(std::function<std::string()> getter);

    // /resume 对账（§6.3）：返回并暂存 deferred notices（不唤醒）；takeRecoveredNotices 取走。
    std::vector<CLFBackgroundJobNotice> reconcileSession(const std::string& sessionFile);
    std::vector<CLFBackgroundJobNotice> takeRecoveredNotices();

    const CLFBackgroundShellOptions& options() const { return m_options; }

private:
    CLFBackgroundShellOptions m_options;
    CLFBackgroundRunner m_runner;
    CLFAsyncTaskManager m_tasks;
    std::function<std::string()> m_sessionFileGetter;
    std::atomic<bool> m_autoWake{true};
    std::mutex m_recoveredMutex;
    std::vector<CLFBackgroundJobNotice> m_recovered;

    void publishActivitySnapshot();
    std::uint64_t m_activityEpoch = 0;
    std::uint64_t m_activityRevision = 0;
    std::mutex m_activityPublishMutex;
    mutable std::shared_ptr<const CLF::CLFTypes::CLFActivitySnapshot> m_activityPublished;
    std::mutex m_activityNotifierMutex;
    std::function<void()> m_activityChangedNotifier;
};

} // namespace CLF::CLFCore
