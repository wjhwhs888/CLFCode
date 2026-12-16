// CLFSubagentNoticeView.hpp — 已批准 §13.6 类型化 subagent 完成通知的视图块构造。
// 纯函数：只依赖 CLFViewTypes/ViewText；不读 Manager/会话/日志、不解析 legacy 文案。
#pragma once

#include <string>

#include "CLFView/CLFViewTypes.hpp"

namespace CLF::CLFView {

// Repl 只做领域→输入字段映射；格式化/净化/稳定身份在本视图域内唯一实现。
struct CLFSubagentNoticeInput {
    std::string m_taskId;
    std::string m_name;
    std::string m_text;          // 已有截断规则产生的正文（不含宿主装饰/ANSI 信任）
    std::string m_diagnostic;
    std::string m_cancelSource;
    CLFViewBlockStatus m_status = CLFViewBlockStatus::Notice;   // Ok/Failed/Cancelled
    int m_terminalCode = -1;     // CLFSubagentStatus 数值；只用于稳定 noticeId
    long long m_durationMs = -1;
    long long m_tokens = -1;
};

// m_noticeId = taskId + ":" + 终态枚举码（不用可变文案/耗时/名称拼身份）。
std::string makeSubagentNoticeId(const std::string& taskId, int terminalCode);

// 生成独立 SubagentNotice 块：标签「子任务结果」+状态图标（✓/✗/⏹，ASCII fallback
// 由 Renderer 负责）+耗时/终态tokens+已净化正文；绝不是 User/Assistant。
CLFViewBlock makeSubagentNoticeBlock(const CLFSubagentNoticeInput& input);

} // namespace CLF::CLFView
