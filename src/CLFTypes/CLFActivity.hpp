// CLFActivity.hpp — 活动任务只读合同（设计-UI界面信息显示优化 v1.2 §13.5 冻结版）
//
// 原生只读观测：活动快照只含 active（Queued/Running/Finishing）任务；终态由
// Manager 移除并经类型化通知进 transcript，不在活动条保留“最近终态”。
// Manager 在自有锁内构建不可变 snapshot（≤50 项 active），锁外用原子
// shared_ptr 发布；UI/Hub 只通过 ICLFActivitySource::current() 无锁读取。
// 不写会话/模型上下文，不进 SessionWriter/JSONL；UI 不本地造任务/猜终态。
//
// example:
//   auto snap = std::make_shared<const CLFActivitySnapshot>(...);
//   std::atomic_store(&m_published, std::shared_ptr<const CLFActivitySnapshot>(snap));
//   // UI: auto cur = std::atomic_load(&sourcePublished);

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace CLF::CLFTypes {

enum class CLFActivityKind : std::uint8_t {
    Subagent = 0,
    BackgroundJob = 1
};

// 仅 active 状态（§13.5）：终态不在快照/枚举内。
enum class CLFActivityStatus : std::uint8_t {
    Queued = 0,
    Running = 1,
    Finishing = 2
};

// phase 闭合枚举（§13.5 Progress 修订）。Unknown = 不显示；其余按冻结词表。
enum class CLFActivityPhase : std::uint8_t {
    Unknown = 0,
    Starting = 1,
    WaitingModel = 2,
    ExecutingTool = 3,
    Finalizing = 4
};

// 全部可选；未知/不适用用 -1 / 空 / Unknown。绝不编造百分比/ETA/总数。
struct CLFActivityProgress {
    CLFActivityPhase m_phase = CLFActivityPhase::Unknown;
    std::string m_currentStep;         // 仅 ExecutingTool 的已净化≤40 ASCII 短名；其余空
    int m_iteration = -1;              // 1-based 当前模型轮次；<1 = 未知/省略
    int m_completedSteps = -1;         // 仅 total>0 && 0<=completed<=total 才显示
    int m_totalSteps = -1;
    long long m_tokens = -1;           // -1 未知；>=0 有效
    long long m_lastActivityAtMs = -1; // 与 m_startedAtMs 同一单调绝对毫秒；未知 -1
};

// 一个 active 活动项（id 为 Manager 权威 taskId/jobId）。
struct CLFActivityItem {
    std::string m_id;
    CLFActivityKind m_kind = CLFActivityKind::Subagent;
    std::string m_name;                // 已净化/截断显示名（≤40 ASCII 短标签）
    CLFActivityStatus m_status = CLFActivityStatus::Running;
    long long m_startedAtMs = -1;      // 同一单调绝对毫秒；未知 -1（elapsed clamp>=0）
    std::optional<CLFActivityProgress> m_progress;
};

// 不可变已发布快照（active-only，≤50 项；epoch 进程内单调，reset/重建先增 epoch）。
struct CLFActivitySnapshot {
    std::uint64_t m_epoch = 0;
    std::uint64_t m_revision = 0;
    std::vector<CLFActivityItem> m_items;
};

// subagent 只读进度观测补充（已批准《设计-subagent只读进度与通知tap补充》）：
// 仅在子 loop 自有线程的明确检查点同步调用；observer 实现必须非阻塞、
// 无异常逃逸，不得改变子任务调度/取消/落库/通知/结果。字段沿用上方冻结语义。
struct CLFAgentProgressUpdate {
    CLFActivityProgress m_progress;
};

class ICLFAgentProgressObserver {
public:
    virtual ~ICLFAgentProgressObserver() = default;
    virtual void onAgentProgress(const CLFAgentProgressUpdate& update) noexcept = 0;
};

// 只读活动源：current() 由 provider 用 atomic_load 无锁读取（不得加 Manager 锁）。
class ICLFActivitySource {
public:
    virtual ~ICLFActivitySource() = default;
    virtual std::shared_ptr<const CLFActivitySnapshot> current() const = 0;
};

} // namespace CLF::CLFTypes
