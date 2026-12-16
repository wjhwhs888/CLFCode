// CLFSubagentNoticeView.cpp — 类型化 subagent 完成通知纯视图构造（§13.6）
#include "CLFView/CLFSubagentNoticeView.hpp"

#include <utility>

#include "CLFView/CLFViewText.hpp"

namespace CLF::CLFView {

std::string makeSubagentNoticeId(const std::string& taskId, int terminalCode) {
    return taskId + ":" + std::to_string(terminalCode);
}

CLFViewBlock makeSubagentNoticeBlock(const CLFSubagentNoticeInput& input) {
    CLFViewBlock b;
    b.m_noticeId = makeSubagentNoticeId(input.m_taskId, input.m_terminalCode);
    b.m_turnId = "notice";
    b.m_blockId = "notice:" + b.m_noticeId;
    b.m_kind = CLFViewBlockKind::SubagentNotice;
    b.m_status = input.m_status;
    b.m_trusted = true;
    b.m_sanitizeAsData = false;

    const std::string safeTask = CLFViewText::sanitizeUntrusted(input.m_taskId);
    const std::string safeNameRaw = CLFViewText::sanitizeUntrusted(input.m_name);
    const std::string name = safeNameRaw.empty() ? safeTask : safeNameRaw;

    const char* glyph = "•";
    const char* statusText = "通知";
    if (input.m_status == CLFViewBlockStatus::Ok) {
        glyph = "✓"; statusText = "完成";
    } else if (input.m_status == CLFViewBlockStatus::Failed) {
        glyph = "✗"; statusText = "失败";
    } else if (input.m_status == CLFViewBlockStatus::Cancelled) {
        glyph = "⏹"; statusText = "已取消";
    }
    // 标签/状态固定前缀（Renderer ASCII fallback 识别 ✓/✗/⏹）；其后均可信边界内
    // 的净化显示名。耗时与终态 tokens 只在后端给出有效值时显示。
    b.m_title = std::string(glyph) + " 子任务结果 · " + name + " · " + statusText;
    if (input.m_durationMs >= 0) {
        b.m_title += " · " + std::to_string(input.m_durationMs / 1000) + "s";
    }
    if (input.m_status == CLFViewBlockStatus::Ok && input.m_tokens >= 0) {
        b.m_title += " · " + std::to_string(input.m_tokens) + " tok";
    }

    std::string body = input.m_text;
    if (body.empty()) body = input.m_diagnostic;
    if (input.m_status == CLFViewBlockStatus::Failed && !input.m_diagnostic.empty()
        && body.find(input.m_diagnostic) == std::string::npos) {
        if (!body.empty()) body += "\n";
        body += "失败原因: " + input.m_diagnostic;
    }
    if (!body.empty()) {
        const std::string safe = CLFViewText::sanitizeUntrusted(body);
        std::size_t pos = 0;
        while (pos < safe.size()) {
            const std::size_t nl = safe.find('\n', pos);
            const std::size_t end = nl == std::string::npos ? safe.size() : nl;
            // 结果正文作为次要信息显式 Muted：color-on 时灰色可读，且明确发射
            // 灰+reset，避免复用前一行 Success 绿 tone 的终端样式延续（Round49真机观察）。
            b.m_lines.push_back(CLFViewLine{safe.substr(pos, end - pos), CLFViewTone::Muted});
            if (nl == std::string::npos) break;
            pos = nl + 1;
            if (pos == safe.size()) break;   // 末尾换行不造空幽灵行
        }
    }
    return b;
}

} // namespace CLF::CLFView
