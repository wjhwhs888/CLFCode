// CLFUiProjector.cpp — 领域事件投影第一阶段（设计 v1.2 §13.3/§13.4）

#include "CLFView/CLFUiProjector.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "CLFTypes/CLFEvents.hpp"
#include "CLFView/CLFViewText.hpp"

namespace CLF::CLFView {

using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventType;

namespace {

// 单行宿主标题：净化不可信片段并把换行折叠为空格，避免标题行被伪造。
std::string safeTitlePart(const std::string& raw) {
    std::string s = CLFViewText::sanitizeUntrusted(raw);
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
}

std::vector<CLFViewLine> splitToneLines(const std::string& safeText, CLFViewTone tone) {
    std::vector<CLFViewLine> lines;
    if (safeText.empty()) return lines;
    std::size_t pos = 0;
    while (pos <= safeText.size()) {
        const std::size_t nl = safeText.find('\n', pos);
        const std::size_t end = (nl == std::string::npos) ? safeText.size() : nl;
        lines.push_back(CLFViewLine{safeText.substr(pos, end - pos), tone});
        if (nl == std::string::npos) break;
        pos = nl + 1;
        if (pos == safeText.size()) {
            lines.push_back(CLFViewLine{std::string(), tone});
            break;
        }
    }
    return lines;
}

std::string firstLine(const std::string& safe) {
    const std::size_t nl = safe.find('\n');
    return nl == std::string::npos ? safe : safe.substr(0, nl);
}

std::string makeToolTitle(const char* prefix, const std::string& nameRaw,
                          const std::string& targetSafe) {
    std::string title(prefix);
    title += safeTitlePart(nameRaw);
    if (!targetSafe.empty()) {
        title += ' ';
        title += targetSafe;
    }
    return title;
}

} // namespace

void CLFUiProjector::reset() {
    m_revision = 0;
    m_turnId.clear();
    m_assistantText.clear();
    m_assistantFinalized = false;
    m_toolTargets.clear();
}

CLFViewEvent CLFUiProjector::emit(CLFViewEventKind kind, const CLFViewBlock& block) {
    CLFViewEvent ev;
    ev.m_revision = nextRevision();
    ev.m_kind = kind;
    ev.m_block = block;
    return ev;
}

void CLFUiProjector::syncTurn(const std::string& turnId) {
    if (turnId.empty() || turnId == m_turnId) return;
    // 未见 TurnStarted（旧测试/截断流）但新 turnId 出现：按新回合重新开始累积。
    m_turnId = turnId;
    m_assistantText.clear();
    m_assistantFinalized = false;
    m_toolTargets.clear();
}

CLFViewBlock CLFUiProjector::makeAssistantBlock(const std::string& turnId,
                                                CLFViewBlockStatus status,
                                                const std::string& rawText) const {
    CLFViewBlock b;
    b.m_blockId = "assistant:" + turnId;
    b.m_turnId = turnId;
    b.m_kind = CLFViewBlockKind::Assistant;
    b.m_status = status;
    const std::string safe = CLFViewText::sanitizeUntrusted(rawText);
    b.m_copyText = safe;
    b.m_lines = splitToneLines(safe, CLFViewTone::Normal);
    b.m_trusted = false;
    b.m_sanitizeAsData = true;
    return b;
}

std::vector<CLFViewEvent> CLFUiProjector::onTurnStarted(const CLFAgentEvent& ev) {
    m_turnId = ev.m_turnId;
    m_assistantText.clear();
    m_assistantFinalized = false;
    m_toolTargets.clear();

    std::vector<CLFViewEvent> out;
    if (ev.m_text.empty()) return out;
    CLFViewBlock b;
    b.m_blockId = "user:" + ev.m_turnId;
    b.m_turnId = ev.m_turnId;
    b.m_kind = CLFViewBlockKind::User;
    b.m_status = CLFViewBlockStatus::Ok;
    const std::string safe = CLFViewText::sanitizeUntrusted(ev.m_text);
    b.m_copyText = safe;
    b.m_lines = splitToneLines(safe, CLFViewTone::Normal);
    b.m_trusted = false;
    b.m_sanitizeAsData = true;
    out.push_back(emit(CLFViewEventKind::BlockClosed, b));
    return out;
}

std::vector<CLFViewEvent> CLFUiProjector::onContentDelta(const CLFAgentEvent& ev) {
    if (ev.m_turnId.empty() || ev.m_text.empty()) return {};
    syncTurn(ev.m_turnId);
    if (m_assistantFinalized) return {};   // 终态后迟到 delta 忽略

    m_assistantText += ev.m_text;
    CLFViewEvent e;
    e.m_revision = nextRevision();
    e.m_kind = CLFViewEventKind::AssistantDelta;
    e.m_block.m_blockId = "assistant:" + m_turnId;
    e.m_block.m_turnId = m_turnId;
    e.m_block.m_kind = CLFViewBlockKind::Assistant;
    e.m_block.m_status = CLFViewBlockStatus::Streaming;
    e.m_text = ev.m_text;
    e.m_tone = CLFViewTone::Normal;
    return {e};
}

std::vector<CLFViewEvent> CLFUiProjector::onTurnFinished(const CLFAgentEvent& ev) {
    if (ev.m_turnId.empty() && m_turnId.empty()) return {};
    syncTurn(ev.m_turnId);
    if (m_assistantFinalized) return {};
    m_assistantFinalized = true;

    const std::string& rawFinal = !ev.m_text.empty() ? ev.m_text : m_assistantText;
    if (rawFinal.empty()) return {};   // 空终态不造空 assistant 块（S0 口径）

    const CLFViewBlock b = makeAssistantBlock(m_turnId, CLFViewBlockStatus::Ok, rawFinal);
    return {emit(CLFViewEventKind::BlockClosed, b)};
}

std::vector<CLFViewEvent> CLFUiProjector::onInterrupted(const CLFAgentEvent& ev) {
    if (m_assistantFinalized) return {};
    if (!ev.m_turnId.empty()) syncTurn(ev.m_turnId);
    if (m_turnId.empty()) return {};
    m_assistantFinalized = true;
    if (m_assistantText.empty() && !ev.m_inputCommitted) return {};
    const CLFViewBlock b = makeAssistantBlock(m_turnId, CLFViewBlockStatus::Interrupted,
                                              m_assistantText);
    return {emit(CLFViewEventKind::BlockClosed, b)};
}

std::vector<CLFViewEvent> CLFUiProjector::onTurnFailed(const CLFAgentEvent& ev) {
    if (m_assistantFinalized) return {};
    if (!ev.m_turnId.empty()) syncTurn(ev.m_turnId);
    if (m_turnId.empty() && ev.m_errorText.empty()) return {};
    m_assistantFinalized = true;

    std::vector<CLFViewEvent> out;
    if (!m_assistantText.empty()) {
        const CLFViewBlock partial = makeAssistantBlock(
            m_turnId, CLFViewBlockStatus::Failed, m_assistantText);
        out.push_back(emit(CLFViewEventKind::BlockClosed, partial));
    }

    const std::string turnId = !ev.m_turnId.empty() ? ev.m_turnId : m_turnId;
    const std::string safe = CLFViewText::sanitizeUntrusted(ev.m_errorText);
    CLFViewBlock err;
    err.m_blockId = "error:" + turnId;
    err.m_turnId = turnId;
    err.m_kind = CLFViewBlockKind::Error;
    err.m_status = CLFViewBlockStatus::Failed;
    const std::string line = firstLine(safe);
    err.m_title = "✗ " + CLFViewText::truncateToWidth(line, 80);
    err.m_copyText = safe;
    err.m_lines = splitToneLines(safe, CLFViewTone::Error);
    err.m_trusted = false;
    err.m_sanitizeAsData = true;
    out.push_back(emit(CLFViewEventKind::FinalError, err));
    return out;
}

std::vector<CLFViewEvent> CLFUiProjector::onToolStarted(const CLFAgentEvent& ev) {
    if (ev.m_turnId.empty() || ev.m_callId.empty()) return {};
    const std::string targetSafe = safeTitlePart(ev.m_argsPreview);
    m_toolTargets[ToolKey{ev.m_turnId, ev.m_callId}] = targetSafe;

    CLFViewBlock b;
    b.m_blockId = "tool:" + ev.m_callId;
    b.m_turnId = ev.m_turnId;
    b.m_callId = ev.m_callId;
    b.m_kind = CLFViewBlockKind::ToolInvocation;
    b.m_status = CLFViewBlockStatus::Running;
    b.m_title = makeToolTitle("⋯ ", ev.m_name, targetSafe);
    b.m_trusted = true;
    b.m_sanitizeAsData = false;
    return {emit(CLFViewEventKind::BlockOpened, b)};
}

std::vector<CLFViewEvent> CLFUiProjector::onToolFinished(const CLFAgentEvent& ev) {
    if (ev.m_turnId.empty() || ev.m_callId.empty()) return {};
    const ToolKey key{ev.m_turnId, ev.m_callId};
    auto targetIt = m_toolTargets.find(key);
    const std::string targetSafe = targetIt == m_toolTargets.end() ? std::string() : targetIt->second;
    if (targetIt != m_toolTargets.end()) m_toolTargets.erase(targetIt);

    const bool cancelled = !ev.m_ok && ev.m_errorKind == "interrupted";
    const CLFViewBlockStatus status = ev.m_ok ? CLFViewBlockStatus::Ok
                                       : (cancelled ? CLFViewBlockStatus::Cancelled
                                                    : CLFViewBlockStatus::Failed);
    const char* prefix = ev.m_ok ? "✓ " : (cancelled ? "⏹ " : "✗ ");

    CLFViewBlock b;
    b.m_blockId = "tool:" + ev.m_callId;
    b.m_turnId = ev.m_turnId;
    b.m_callId = ev.m_callId;
    b.m_kind = CLFViewBlockKind::ToolInvocation;
    b.m_status = status;
    b.m_title = makeToolTitle(prefix, ev.m_name, targetSafe);
    b.m_trusted = true;
    b.m_sanitizeAsData = false;

    if (!ev.m_warningText.empty()) {
        const std::string safeWarn = CLFViewText::sanitizeUntrusted(ev.m_warningText);
        const auto warnLines = splitToneLines(safeWarn, CLFViewTone::Warning);
        b.m_lines.insert(b.m_lines.end(), warnLines.begin(), warnLines.end());
    }
    if (!ev.m_ok) {
        // 过渡 fallback：typed outcome/errorCode/reason 尚未由后端追加前，用 legacy
        // displayError（或原始 summary）作为失败诊断数据行；仅净化不改写语义。
        const std::string& diagnosticRaw =
            !ev.m_displayError.empty() ? ev.m_displayError : ev.m_summary;
        if (!diagnosticRaw.empty()) {
            const std::string safe = CLFViewText::sanitizeUntrusted(diagnosticRaw);
            const auto diagLines = splitToneLines(safe, CLFViewTone::Error);
            b.m_lines.insert(b.m_lines.end(), diagLines.begin(), diagLines.end());
        }
    }
    if (!ev.m_summary.empty()) {
        b.m_copyText = CLFViewText::sanitizeUntrusted(ev.m_summary);
    }
    return {emit(CLFViewEventKind::BlockClosed, b)};
}

std::vector<CLFViewEvent> CLFUiProjector::project(const CLFAgentEvent& ev) {
    switch (ev.m_type) {
        case CLFEventType::TurnStarted: return onTurnStarted(ev);
        case CLFEventType::ContentDelta: return onContentDelta(ev);
        case CLFEventType::TurnFinished: return onTurnFinished(ev);
        case CLFEventType::Interrupted: return onInterrupted(ev);
        case CLFEventType::TurnFailed: return onTurnFailed(ev);
        case CLFEventType::ToolStarted: return onToolStarted(ev);
        case CLFEventType::ToolFinished: return onToolFinished(ev);
        default: return {};
    }
}

} // namespace CLF::CLFView
