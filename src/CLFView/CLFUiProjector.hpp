// CLFUiProjector.hpp — 领域事件 → 类型化视图事件（设计 v1.2 §2.1/§13.3/§13.4）
//
// 归口 clf_view（只依赖 clf_types；不依赖 core/TUI/FTXUI，无 I/O/线程）。
// 当前为 V1-B 第一阶段（过渡态）：
//   - Conversation：TurnStarted→User 终态块；ContentDelta→同一 assistant:<turnId>
//     流式 AssistantDelta（累积 raw 文本）；TurnFinished→全文替换 final(Ok)；
//     Interrupted→把未定稿 assistant 块收敛为 Interrupted；TurnFailed→可有的
//     未定稿 assistant 收敛为 Failed + 一个 FinalError 块。
//   - ToolStarted/ToolFinished：使用后端已发的安全 argsPreview/name 生成
//     tool:<callId> 运行/终态块（Running→Ok/Failed/Cancelled）；文案只做安全净化，
//     尚不消费 CLFToolOutcomeMeta（Outcome/耗时/统计/Diff 待后端事实字段批次）。
//     失败诊断暂用 legacy displayError/summary 摘要行（fallback）。
//   - TurnError：只认后端 CLFNoticeClass——TransientStatus→一条 TransientStatus
//     视图事件（单行瞬态槽，不落块）；FinalError→一个 error:<turnId> 终态错误块；
//     None/HistoryNotice 不投影。TurnFailed 后到时不重复 error 块。
//   - 其余事件（ReasoningDelta/StatusChanged/TodoUpdated/DiffPreview/History*）
//     暂不投影；通知类待类型化 tap。
//   - 需 ev.m_turnId（工具事件由 ToolExecutor 新填 turnId）；无身份事件忽略。
//
// example:
//   CLF::CLFView::CLFUiProjector p;
//   auto evs = p.project(agentEvent);   // 0..N 个 CLFViewEvent，revision 单调
//   for (const auto& e : evs) store.apply(e);

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "CLFView/CLFViewTypes.hpp"

namespace CLF::CLFTypes { struct CLFAgentEvent; }

namespace CLF::CLFView {

class CLFUiProjector {
public:
    CLFUiProjector() = default;

    // 重新开始一次视图流（/clear、resume 新历史）：清空回合/流式/工具目标状态，
    // revision 从 0 重新计。
    void reset();

    int protocolVersion() const noexcept { return kClfViewProtocolVersion; }
    std::uint64_t revision() const noexcept { return m_revision; }
    const std::string& currentTurnId() const noexcept { return m_turnId; }

    // 生成下一条视图事件的单调 revision（从 1 开始；project 内部使用）。
    std::uint64_t nextRevision() noexcept { return ++m_revision; }

    // 领域事件 → 0..N 条视图事件（按发射顺序追加 revision）。不抛异常。
    std::vector<CLFViewEvent> project(const CLF::CLFTypes::CLFAgentEvent& ev);

private:
    using ToolKey = std::pair<std::string, std::string>;   // (turnId, callId)

    CLFViewEvent emit(CLFViewEventKind kind, const CLFViewBlock& block);
    void syncTurn(const std::string& turnId);
    std::vector<CLFViewEvent> onTurnStarted(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onContentDelta(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onTurnFinished(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onInterrupted(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onTurnFailed(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onTurnError(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onToolStarted(const CLF::CLFTypes::CLFAgentEvent& ev);
    std::vector<CLFViewEvent> onToolFinished(const CLF::CLFTypes::CLFAgentEvent& ev);

    CLFViewBlock makeAssistantBlock(const std::string& turnId,
                                    CLFViewBlockStatus status,
                                    const std::string& rawText) const;

    std::uint64_t m_revision = 0;
    std::string m_turnId;
    std::string m_assistantText;          // 当前回合 raw delta 累积（final 替换）
    bool m_assistantFinalized = false;
    bool m_errorBlockEmitted = false;     // TurnError(FinalError) 已落 error:<turnId>，TurnFailed 不重复
    std::map<ToolKey, std::string> m_toolTargets;   // 已净化 argsPreview，供终态复用
};

} // namespace CLF::CLFView
