// CLFSubagentManager.hpp — subagent S1 Manager 骨架（设计 v3 §3.2/3.3/4.1/§七 S1）
//
// 复用 B1 CLFAsyncTaskManager 的任务线程/完成队列/wake/取消基础设施；本类补
// subagent 语义：ICLFSubagentChild fake seam、spec 装配（stream=false/
// contextCompression=false/securityMode/vision/depth/allowSubagent）、结果
// 截断、取消优先 CAS、tokens 缓存、hasPendingWork/waitForIdle。
// 落盘（subagent_launch/finish）与 reconcile 的完整实现在 S5；本骨架提供
// 钩子但不在 S1 写父会话文件。

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "CLFCore/CLFAsyncTaskManager.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFTypes/CLFActivity.hpp"
#include "CLFTypes/CLFTypes.hpp"

namespace CLF::CLFCore {

enum class CLFSubagentStatus { Running, Completed, Failed, Cancelled };

struct CLFSubagentTaskInfo {
    std::string m_taskId;      // "sub-" + 8 hex
    std::string m_name;        // 净化后 ≤40 字符
    CLFSubagentStatus m_status = CLFSubagentStatus::Running;
    int         m_depth = 1;
    long long   m_tokens = 0;  // 完成时缓存（不读运行中 child）
    std::chrono::steady_clock::time_point m_startedAt{};
};

struct CLFSubagentCompletion {
    CLFSubagentTaskInfo m_info;
    std::string m_text;         // 最终回答（按 subagent_result_max_chars 截断）
    std::string m_diagnostic;   // Failed 原因；Completed 为空
    long long   m_durationMs = 0;
    std::string m_cancelSource; // "" / kill / clear / resume / exit
};

// 已批准 §13.6 只读 UI 通知 tap 记录：Manager 终态生产，仅 UI 泵线程 drain。
// m_completion 为既有已截断结果副本；m_sequence 仅入队顺序/诊断，不作 noticeId。
struct CLFSubagentNoticeRecord {
    CLFSubagentCompletion m_completion;
    std::uint64_t m_sequence = 0;
};

// S3：completion → 父级上下文看到的通知（§4.3 系统通知头 + task-notification 块）。
// 每个 completion 保持独立 CLFSubagentNotice（单 taskId，turn 行去重原子）；
// 多条通知在同一合成回合内按完成顺序逐条注入。
std::string formatSubagentNoticeText(const CLFSubagentCompletion& completion);
CLFSubagentNotice makeSubagentNotice(const CLFSubagentCompletion& completion);
std::vector<CLFSubagentNotice> makeSubagentNotices(
    const std::vector<CLFSubagentCompletion>& completions);

struct CLFSubagentSpec {
    CLFAgentConfig m_config;       // 已覆盖 stream=false / contextCompression=false
    std::string m_historyDir;      // 子会话根目录（已拼好父 stem；S2 子侧再加 taskId）
    std::string m_name;
    std::string m_brief;           // 已追加输出契约（由工具层拼）
    std::string m_securityMode;    // 父级当前模式
    bool        m_visionEnabled = false;
    bool        m_allowSubagent = false;
    int         m_depth = 1;
    std::string m_taskId;          // manager 在子线程内填入（S2 child 用于子目录 taskId）
};

class ICLFSubagentChild {
public:
    virtual ~ICLFSubagentChild() = default;
    // 构造完成装配（S2 真 child 已建会话文件）；run 跑单回合。
    virtual CLFTurnOutcome run() = 0;
    virtual void requestInterrupt() = 0;
    virtual long long totalTokens() const = 0;
    // 已批准只读进度补充：可选安装；fake/旧 child 默认 no-op，真实 child 转发 loop。
    virtual void setProgressObserver(CLF::CLFTypes::ICLFAgentProgressObserver*) noexcept {}
};

class CLFSubagentManager : public CLF::CLFTypes::ICLFActivitySource {
public:
    using ChildFactory = std::function<std::unique_ptr<ICLFSubagentChild>(const CLFSubagentSpec&)>;
    using ChildFactoryShared = std::function<std::shared_ptr<ICLFSubagentChild>(const CLFSubagentSpec&)>;
    struct ProgressSink;   // 内部只读进度槽（定义私有于 cpp；Task 自有共享）

    CLFSubagentManager(const CLFAgentConfig& parentConfig, ChildFactory factory);
    ~CLFSubagentManager();
    CLFSubagentManager(const CLFSubagentManager&) = delete;
    CLFSubagentManager& operator=(const CLFSubagentManager&) = delete;

    // 装配（main / 未来 S4/S6 接线）
    void setParentSessionFileGetter(std::function<std::string()> getter);
    void setParentSecurityModeGetter(std::function<std::string()> getter);
    void setParentVisionEnabledGetter(std::function<bool()> getter); // additive：运行时 /vision 继承
    void setParentDepth(int parentDepth);                            // additive：未来孙代理深度测试
    void setWakeCallback(std::function<void()> callback);

    // 派发（工具 handler 线程）：准入 + 起子线程；factory 在子线程内调用
    bool launch(const std::string& name, const std::string& brief,
                const std::string& turnId, std::string& outTaskId, std::string& outError);

    // 前端（UI 主线程 / 无头 drain）
    std::vector<CLFSubagentCompletion> takeCompletions();  // 只搬队列，不 join
    // 已批准只读类型化通知 tap：仅 UI 泵线程调用，搬空并返回待显示记录（不影响
    // 既有 takeCompletions/autoWake/持久化）；不写会话/模型上下文。
    std::vector<CLFSubagentNoticeRecord> drainSubagentNotices();
    bool hasPendingSubagentNotices() const;
    std::vector<CLFSubagentTaskInfo>   listTasks() const;
    std::vector<CLFSubagentCompletion> listRecent() const; // 最近终态（含 cancelled，供 /subagent list）
    bool cancel(const std::string& taskId, const char* source = "kill"); // 受理取消（CAS 立即终态）
    void cancelAll(const char* source = "kill");
    void cancelAllAndJoin(const char* source = "exit");
    void setAutoWake(bool on);
    bool autoWake() const;
    int  activeCount() const;
    // V2a 只读 ActivitySource（§13.5）：current() 无锁读取原子发布的 active-only
    // 快照；Manager 在 launch 成功/任务终态后锁外发布新 revision（新 Manager 新 epoch）。
    // subagent v3 目前只映射 Running + 无进度（不造 Queued/Finishing/步数/tokens）。
    std::shared_ptr<const CLF::CLFTypes::CLFActivitySnapshot> current() const override;
    // 可选只读变化通知（Hub/UI 注入）：每次新快照原子发布后锁外调用；只做
    // dirty/线程安全唤醒，异常吞掉；不传状态、不重入任务状态机。
    void setActivityChangedNotifier(std::function<void()> cb);
    long long totalChildTokens() const;
    bool hasPendingWork() const;   // activeCount()>0 || hasCompletions()
    void waitForIdle();            // activeCount()==0（有界日志由底座给）

    // S5 才实现持久化对账；S1 骨架返回空（保留稳定签名）。
    std::vector<CLFSubagentNotice> reconcileSession(const std::string& sessionFile);
    std::vector<CLFSubagentNotice> takeRecoveredNotices();

private:
    CLFAgentConfig m_parentConfig;
    ChildFactory m_factory;
    CLFAsyncTaskManager m_tasks;
    std::function<std::string()> m_parentSessionFileGetter;
    std::function<std::string()> m_parentSecurityModeGetter;
    std::function<bool()> m_parentVisionEnabledGetter;
    std::atomic<bool> m_autoWake{true};
    std::atomic<long long> m_totalChildTokens{0};
    std::atomic<int> m_parentDepth{0};
    int m_maxDepth = 1;
    int m_maxActive = 2;
    int m_maxResultChars = 4000;
    mutable std::mutex m_recoveredMutex;
    std::vector<CLFSubagentNotice> m_recovered;
    std::unordered_set<std::string> m_shownRecovered; // 同一进程内 /resume 幂等：同 taskId 孤儿提示只显示一次
    mutable std::mutex m_recentMutex;
    std::vector<CLFSubagentCompletion> m_recent;
    // 仅内存的类型化 UI 通知 tap（终态 onTerminal 入队；drain 不限 UI 线程数但
    // 生产设计仅 Repl 泵调用；与既有 m_tasks completion 队列分离互不消费）。
    mutable std::mutex m_noticeTapMutex;
    std::deque<CLFSubagentNoticeRecord> m_noticeTap;
    std::uint64_t m_noticeTapSequence = 0;
    void enqueueSubagentNotice(const CLFSubagentCompletion& completion);

    // V2 已批准只读进度：每个子任务独立线程安全 progress sink（Task 自有），
    // observer 更新 sink 后通知 Manager 锁外发布新快照；终态关闭 sink/移除映射，
    // 迟到更新忽略，不复活 active。不改任务状态机/通知语义；不写会话/模型。
    void onSubagentProgress(const std::string& taskId) noexcept;
    std::mutex m_progressMutex;
    std::unordered_map<std::string, std::shared_ptr<ProgressSink>> m_progressSinks;

    // V2a 只读活动快照（不改任务状态机/通知语义；不写会话/模型）。
    void publishActivitySnapshot();
    std::uint64_t m_activityEpoch = 0;
    std::uint64_t m_activityRevision = 0;
    std::mutex m_activityPublishMutex;
    mutable std::shared_ptr<const CLF::CLFTypes::CLFActivitySnapshot> m_activityPublished;
    std::mutex m_activityNotifierMutex;
    std::function<void()> m_activityChangedNotifier;
};

} // namespace CLF::CLFCore
