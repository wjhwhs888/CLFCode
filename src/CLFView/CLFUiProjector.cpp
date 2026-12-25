// CLFUiProjector.cpp — 领域事件投影第一阶段（设计 v1.2 §13.3/§13.4）

#include "CLFView/CLFUiProjector.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "CLFTypes/CLFEvents.hpp"
#include "CLFView/CLFViewText.hpp"
#include "CLFView/CLFViewToolOutcome.hpp"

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

// 原始 stdout/stderr 的非空行（CRLF/CR 归一换行；只保留有内容的行，顺序不变）。
std::vector<std::string> nonEmptyRawLines(const std::string& raw) {
    std::vector<std::string> lines;
    std::string cur;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '\r') {
            if (i + 1 < raw.size() && raw[i + 1] == '\n') ++i;
            if (!cur.empty()) { lines.push_back(std::move(cur)); cur.clear(); }
        } else if (c == '\n') {
            if (!cur.empty()) { lines.push_back(std::move(cur)); cur.clear(); }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) lines.push_back(std::move(cur));
    return lines;
}

std::string firstLine(const std::string& safe) {
    const std::size_t nl = safe.find('\n');
    return nl == std::string::npos ? safe : safe.substr(0, nl);
}

CLFViewBlock makeErrorBlock(const std::string& turnId, const std::string& rawError) {
    const std::string safe = CLFViewText::sanitizeUntrusted(rawError);
    CLFViewBlock err;
    err.m_blockId = "error:" + turnId;
    err.m_turnId = turnId;
    err.m_kind = CLFViewBlockKind::Error;
    err.m_status = CLFViewBlockStatus::Failed;
    err.m_title = "✗ " + CLFViewText::truncateToWidth(firstLine(safe), 80);
    err.m_copyText = safe;
    err.m_lines = splitToneLines(safe, CLFViewTone::Error);
    err.m_trusted = false;
    err.m_sanitizeAsData = true;
    return err;
}

// 瞬态槽为单行：首尾空白去除，内部连续空白（含换行）折叠为一个空格。
std::string toSingleStatusLine(const std::string& safe) {
    std::string out;
    bool pendingSpace = false;
    for (char ch : safe) {
        if (ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r') {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(ch);
    }
    return out;
}

// §13.1 字节大小：1024 进制；<1024 显示 "N B"，否则一位小数 "X.Y KB"。
std::string formatByteSize(long long bytes) {
    if (bytes < 0) return std::string();
    if (bytes < 1024) return std::to_string(bytes) + " B";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    return std::string(buf);
}

// 成功簿记默认不占主显示区的内部工具（§3.2）：仅成功隐藏，异常仍落错误卡；
// 详细/verbose视图保留全部块供审计。名字与后端注册名一致，不从参数猜。
bool isQuietBookkeepingTool(const std::string& name) {
    return name == "todo_write" || name == "compress_context";
}

// §3.2 紧凑耗时：后端实际handler耗时ms；<1s用毫秒避免0.0s误导，<60s一位小数秒，
// 更久用整数分钟/秒。仅显示，不参与outcome或任何业务判定；未知(-1)不调用。
std::string formatToolDuration(int durationMs) {
    if (durationMs < 0) return std::string();
    if (durationMs < 1000) return std::to_string(durationMs) + "ms";
    if (durationMs < 60000) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1fs", static_cast<double>(durationMs) / 1000.0);
        return std::string(buf);
    }
    const long long totalSeconds = (static_cast<long long>(durationMs) + 500) / 1000;
    const long long minutes = totalSeconds / 60;
    const long long seconds = totalSeconds % 60;
    if (seconds == 0) return std::to_string(minutes) + "m";
    return std::to_string(minutes) + "m" + std::to_string(seconds) + "s";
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
    m_errorBlockEmitted = false;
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
    m_errorBlockEmitted = false;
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
    m_errorBlockEmitted = false;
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

    if (!m_errorBlockEmitted) {
        const std::string turnId = !ev.m_turnId.empty() ? ev.m_turnId : m_turnId;
        m_errorBlockEmitted = true;
        out.push_back(emit(CLFViewEventKind::FinalError,
                           makeErrorBlock(turnId, ev.m_errorText)));
    }
    return out;
}

std::vector<CLFViewEvent> CLFUiProjector::onTurnError(const CLFAgentEvent& ev) {
    using CLF::CLFTypes::CLFNoticeClass;
    if (ev.m_noticeClass == CLFNoticeClass::None
        || ev.m_noticeClass == CLFNoticeClass::HistoryNotice
        || ev.m_text.empty()) {
        return {};
    }
    if (ev.m_noticeClass == CLFNoticeClass::TransientStatus) {
        // 只进独立单行状态槽：不建块、不改内容 revision；成功/终态由 Store 清槽。
        const std::string single = toSingleStatusLine(CLFViewText::sanitizeUntrusted(ev.m_text));
        if (single.empty()) return {};
        CLFViewEvent slot;
        slot.m_revision = nextRevision();
        slot.m_kind = CLFViewEventKind::TransientStatus;
        slot.m_text = single;
        slot.m_tone = CLFViewTone::Warning;
        return {slot};
    }
    // FinalError：落 error:<turnId> 终态错误块（同一失败随后若来 TurnFailed 不再重复块）。
    if (!ev.m_turnId.empty()) syncTurn(ev.m_turnId);
    const std::string turnId = !ev.m_turnId.empty() ? ev.m_turnId : m_turnId;
    if (turnId.empty() || m_errorBlockEmitted) return {};
    m_errorBlockEmitted = true;
    return {emit(CLFViewEventKind::FinalError, makeErrorBlock(turnId, ev.m_text))};
}

std::vector<CLFViewEvent> CLFUiProjector::onToolStarted(const CLFAgentEvent& ev) {
    if (ev.m_turnId.empty() || ev.m_callId.empty()) return {};
    // 优先消费后端已脱敏的 invocation meta；旧事件回退 m_name/m_argsPreview。
    const std::string name = (ev.m_toolInvocation && !ev.m_toolInvocation->m_safeName.empty())
        ? ev.m_toolInvocation->m_safeName : ev.m_name;
    const std::string target = ev.m_toolInvocation
        ? ev.m_toolInvocation->m_safeTarget : ev.m_argsPreview;
    const std::string targetSafe = safeTitlePart(target);
    m_toolTargets[ToolKey{ev.m_turnId, ev.m_callId}] = targetSafe;

    CLFViewBlock b;
    b.m_blockId = "tool:" + ev.m_callId;
    b.m_turnId = ev.m_turnId;
    b.m_callId = ev.m_callId;
    b.m_kind = CLFViewBlockKind::ToolInvocation;
    b.m_status = CLFViewBlockStatus::Running;
    b.m_title = makeToolTitle("⋯ ", name, targetSafe);
    b.m_actionText = makeToolTitle("⚙ ", name, targetSafe);
    if (ev.m_toolInvocation && ev.m_toolInvocation->m_detailAllowed
        && !ev.m_toolInvocation->m_safeInput.empty()) {
        b.m_inputText = CLFViewText::sanitizeUntrusted(ev.m_toolInvocation->m_safeInput);
    }
    b.m_compactHidden = isQuietBookkeepingTool(name);
    b.m_trusted = true;
    b.m_sanitizeAsData = false;
    return {emit(CLFViewEventKind::BlockOpened, b)};
}

std::vector<CLFViewEvent> CLFUiProjector::onToolFinished(const CLFAgentEvent& ev) {
    if (ev.m_turnId.empty() || ev.m_callId.empty()) return {};
    const ToolKey key{ev.m_turnId, ev.m_callId};
    auto targetIt = m_toolTargets.find(key);
    std::string targetSafe = targetIt == m_toolTargets.end() ? std::string() : targetIt->second;
    if (targetIt != m_toolTargets.end()) m_toolTargets.erase(targetIt);
    if (targetSafe.empty() && ev.m_toolInvocation) {
        targetSafe = safeTitlePart(ev.m_toolInvocation->m_safeTarget);
    }

    const std::string name = (ev.m_toolInvocation && !ev.m_toolInvocation->m_safeName.empty())
        ? ev.m_toolInvocation->m_safeName : ev.m_name;

    // 正式路径：后端 typed outcome 决定状态/符号，UI 不从退出码/工具名猜。
    // 无 typed outcome 的旧事件保留过渡 fallback（m_ok / errorKind=="interrupted"）。
    CLFViewBlockStatus status = CLFViewBlockStatus::Uncertain;
    std::string prefix;
    if (ev.m_toolOutcome) {
        const CLF::CLFTypes::CLFToolOutcome outcome = ev.m_toolOutcome->m_outcome;
        status = viewStatusForToolOutcome(outcome);
        prefix = std::string(toolOutcomeGlyph(outcome)) + " ";
    } else {
        const bool cancelled = !ev.m_ok && ev.m_errorKind == "interrupted";
        status = ev.m_ok ? CLFViewBlockStatus::Ok
                         : (cancelled ? CLFViewBlockStatus::Cancelled
                                      : CLFViewBlockStatus::Failed);
        prefix = ev.m_ok ? "✓ " : (cancelled ? "⏹ " : "✗ ");
    }

    CLFViewBlock b;
    b.m_blockId = "tool:" + ev.m_callId;
    b.m_turnId = ev.m_turnId;
    b.m_callId = ev.m_callId;
    b.m_kind = CLFViewBlockKind::ToolInvocation;
    b.m_status = status;
    b.m_title = makeToolTitle(prefix.c_str(), name, targetSafe);
    b.m_actionText = makeToolTitle("⚙ ", name, targetSafe);
    if (ev.m_toolInvocation && ev.m_toolInvocation->m_detailAllowed
        && !ev.m_toolInvocation->m_safeInput.empty()) {
        b.m_inputText = CLFViewText::sanitizeUntrusted(ev.m_toolInvocation->m_safeInput);
    }
    // 仅成功的内部簿记降噪；失败/取消/部分/不确定/旧失败事件继续显示。
    b.m_compactHidden = isQuietBookkeepingTool(name) && status == CLFViewBlockStatus::Ok;
    b.m_trusted = true;
    b.m_sanitizeAsData = false;

    bool detailFromFacts = false;   // 已由结构化事实生成详情（含“短 stdout 已内联无需重复”的情况）
    if (ev.m_toolOutcome) {
        const CLF::CLFTypes::CLFToolOutcomeMeta& meta = *ev.m_toolOutcome;
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        // §13.2 新建语义：仅成功后端明确 m_operation=="create" 时结果行用「新建」，
        // 动作行仍保留真实工具名；旧生产者/未知 operation 保持原工具名标题。
        const bool createOperation = meta.m_operation == "create"
            && meta.m_outcome == CLFToolOutcome::Success;
        if (createOperation) {
            b.m_title = makeToolTitle(prefix.c_str(), "新建", targetSafe);
        }
        const bool commandFacts = name == "execute_command"
            && (meta.m_stdoutLineCount >= 0 || meta.m_stderrLineCount >= 0);

        // execute_command 正式标题后缀（§3.2/§13.1）：退出码来自后端事实，
        // 白名单 exit1 Success 标“正常结果”；超时/取消无退出码不显示。
        // 实际handler耗时已知时按“退出 · 耗时 · 行数”顺序追加高信号性能信息；
        // fallback m_durationMs=-1不造耗时。
        if (name == "execute_command") {
            if (meta.m_outcome == CLFToolOutcome::Success) {
                if (meta.m_processExitCode.has_value()) {
                    const int code = *meta.m_processExitCode;
                    b.m_title += code == 1 ? " · 退出 1（正常结果）"
                                           : " · 退出 " + std::to_string(code);
                }
                if (meta.m_durationMs >= 0) b.m_title += " · " + formatToolDuration(meta.m_durationMs);
                if (meta.m_stdoutLineCount == 0) {
                    b.m_title += " · 无输出";
                } else if (meta.m_stdoutLineCount > 0) {
                    b.m_title += " · " + std::to_string(meta.m_stdoutLineCount) + " 行";
                }
            } else if (meta.m_outcome == CLFToolOutcome::Failure
                       && meta.m_failureKind == CLFToolFailureKind::ProcessExit
                       && meta.m_processExitCode.has_value()) {
                b.m_title += " · 退出 " + std::to_string(*meta.m_processExitCode);
                if (meta.m_durationMs >= 0) b.m_title += " · " + formatToolDuration(meta.m_durationMs);
            } else if (meta.m_durationMs >= 0) {
                b.m_title += " · " + formatToolDuration(meta.m_durationMs);
            }
        }

        // read_file 正式摘要（§13.1）：实际范围（非请求上限）、实际返回行数、
        // 1024 进制大小；缺失/未知字段直接省略，不猜总数也不输出文件正文。
        // 已知总数大于实际返回时补「共 N 行」，截断读取明示「已截断」。
        if (name == "read_file" && meta.m_outcome == CLFToolOutcome::Success
            && meta.m_readReturnedLineCount >= 0) {
            if (meta.m_readStartLine > 0 && meta.m_readEndLine >= meta.m_readStartLine) {
                b.m_title += ":" + std::to_string(meta.m_readStartLine)
                           + "-" + std::to_string(meta.m_readEndLine);
            }
            b.m_title += " · " + std::to_string(meta.m_readReturnedLineCount) + " 行";
            if (meta.m_readSizeBytes >= 0) {
                b.m_title += " · " + formatByteSize(meta.m_readSizeBytes);
            }
            if (meta.m_readTruncated) {
                if (meta.m_readTotalLineCount > meta.m_readReturnedLineCount) {
                    b.m_title += " · 共 " + std::to_string(meta.m_readTotalLineCount) + " 行";
                }
                b.m_title += " · 已截断";
            }
        }

        // search_content 正式摘要（§13.1）：只用后端权威统计；完整才显示精确
        // 命中行/文件，不完整用 ≥下界并明示「部分结果」；零命中合法显示0处。
        if (name == "search_content" && meta.m_outcome == CLFToolOutcome::Success
            && meta.m_searchMatchedLineCount >= 0 && meta.m_searchMatchedFileCount >= 0) {
            if (meta.m_searchCountsComplete) {
                b.m_title += " · " + std::to_string(meta.m_searchMatchedLineCount) + " 处命中";
                if (meta.m_searchMatchedLineCount > 0) {
                    b.m_title += " · " + std::to_string(meta.m_searchMatchedFileCount) + " 个文件";
                }
            } else {
                if (meta.m_searchMatchedLineCount > 0) {
                    b.m_title += " · ≥" + std::to_string(meta.m_searchMatchedLineCount) + " 处命中";
                    b.m_title += " · ≥" + std::to_string(meta.m_searchMatchedFileCount) + " 个文件";
                }
                b.m_title += " · 部分结果";
            }
        }

        // list_directory 正式摘要（§13.1）：仅后端成功解析出的实际返回条目数；
        // 后端声明 truncated 时只用 ≥N 下界，不当完整总数；未知/失败省略不造。
        if (name == "list_directory" && meta.m_outcome == CLFToolOutcome::Success
            && meta.m_listEntryCount >= 0 && meta.m_listCountsComplete) {
            b.m_title += meta.m_listTruncated
                ? " · ≥" + std::to_string(meta.m_listEntryCount) + " 项"
                : " · " + std::to_string(meta.m_listEntryCount) + " 项";
        }

        // web_fetch 正式摘要：HTTP 状态/实际接收 body 大小/库标记的截断/二进制。
        // target 为请求 URL 的截断安全摘要（不是重定向后的最终 URL，不冒充）。
        if (name == "web_fetch" && meta.m_outcome == CLFToolOutcome::Success) {
            if (meta.m_webHttpStatus >= 0) {
                b.m_title += " · HTTP " + std::to_string(meta.m_webHttpStatus);
            }
            if (meta.m_webBodyBytes >= 0) {
                b.m_title += " · " + formatByteSize(meta.m_webBodyBytes);
            }
            if (meta.m_webBinary) b.m_title += " · 二进制";
            if (meta.m_webTruncated) b.m_title += " · 已截断";
        }
        // run_command_background 启动成功：结果行补真实 taskId，方便后续
        // /background 查看/取消；旧事件无 typed 启动事实时保持原标题不造。
        if (name == "run_command_background" && meta.m_outcome == CLFToolOutcome::Success
            && meta.m_bgLaunchKnown && !meta.m_bgTaskId.empty()) {
            b.m_title += " · 已启动 " + CLFViewText::sanitizeUntrusted(meta.m_bgTaskId);
        }

        // V1-C 详情可用性（第二阶段）：常见工具用已结构化域事实生成可读分区行，
        // 替代 Ctrl+O/verbose 中原始 JSON summary；仍通过 copyText/净化/256KiB 预算。
        if (name == "execute_command"
            && meta.m_stdoutLineCount >= 0 && meta.m_stderrLineCount >= 0) {
            detailFromFacts = true;
            // 成功且 1–2 个非空 stdout 行已由 compact 内联展示（block.lines），详情不再
            // 重复同一 stdout 文本；仅补 stderr 分区（若有）。其它情况输出完整两分区。
            const bool stdoutAlreadyInline = meta.m_outcome == CLFToolOutcome::Success
                && meta.m_stdoutLineCount >= 1 && meta.m_stdoutLineCount <= 2;
            std::string detail;
            auto appendSection = [&](const char* label, int count, const std::string& raw) {
                if (!detail.empty()) {
                    // 上一段 raw 自带的尾换行只作段结束，不额外制造空行。
                    while (!detail.empty() && detail.back() == '\n') detail.pop_back();
                    detail += "\n";
                }
                detail += std::string(label) + " (" + std::to_string(count) + " 行):";
                if (raw.empty()) detail += " (空)";
                else detail += "\n" + CLFViewText::sanitizeUntrusted(raw);
            };
            if (!stdoutAlreadyInline) appendSection("stdout", meta.m_stdoutLineCount, meta.m_stdout);
            if (!stdoutAlreadyInline || !meta.m_stderr.empty()) {
                appendSection("stderr", meta.m_stderrLineCount, meta.m_stderr);
            }
            while (!detail.empty() && detail.back() == '\n') detail.pop_back();
            b.m_copyText = std::move(detail);
        } else if (name == "web_fetch" && meta.m_outcome == CLFToolOutcome::Success
                   && meta.m_webResponseKnown) {
            // web_fetch 可读详情：HTTP 状态 + 已实际接收 body（二进制不展开；截断如实标注）。
            // headers/Set-Cookie 等敏感原文不在此详情暴露；未解析到 body 的旧事件保留 summary fallback。
            detailFromFacts = true;
            std::string detail;
            if (meta.m_webHttpStatus >= 0) detail += "http " + std::to_string(meta.m_webHttpStatus) + "\n";
            const long long bytes = meta.m_webBodyBytes >= 0
                ? meta.m_webBodyBytes : static_cast<long long>(meta.m_webBody.size());
            detail += "body (" + formatByteSize(bytes) + ")";
            if (meta.m_webTruncated) detail += " (已截断)";
            detail += ":";
            if (meta.m_webBinary) detail += " (二进制，省略)";
            else if (meta.m_webBody.empty()) detail += " (空)";
            else {
                detail += "\n" + CLFViewText::sanitizeUntrusted(meta.m_webBody);
                while (!detail.empty() && detail.back() == '\n') detail.pop_back();
            }
            b.m_copyText = std::move(detail);
        } else if (name == "read_file" && meta.m_outcome == CLFToolOutcome::Success
                   && meta.m_readContentKnown) {
            detailFromFacts = true;
            std::string detail = "content (";
            detail += meta.m_readReturnedLineCount >= 0
                ? std::to_string(meta.m_readReturnedLineCount) : std::string("?");
            detail += " 行):";
            if (meta.m_readContent.empty()) detail += " (空)";
            else {
                detail += "\n" + CLFViewText::sanitizeUntrusted(meta.m_readContent);
                while (!detail.empty() && detail.back() == '\n') detail.pop_back();
            }
            b.m_copyText = std::move(detail);
        } else if (name == "run_command_background" && meta.m_outcome == CLFToolOutcome::Success
                   && meta.m_bgLaunchKnown) {
            // 后台启动成功的详情用已解析的可读事实，不再把 handler summary JSON
            // 原样铺到 Ctrl+O；缺内容的旧/异常结构回退到纯 taskId 行。
            detailFromFacts = true;
            std::string detail = "已启动后台任务";
            if (!meta.m_bgTaskId.empty()) {
                detail += " " + CLFViewText::sanitizeUntrusted(meta.m_bgTaskId);
            }
            if (!meta.m_bgContent.empty()) {
                detail += "\n" + CLFViewText::sanitizeUntrusted(meta.m_bgContent);
            }
            while (!detail.empty() && detail.back() == '\n') detail.pop_back();
            b.m_copyText = std::move(detail);
        }

        // 写操作 diff 正式摘要（第一阶段：仅完整预览时显示后端计数；截断不猜）。
        if (meta.m_outcome == CLFToolOutcome::Success && !meta.m_diffTruncated
            && meta.m_diffAdded >= 0 && meta.m_diffRemoved >= 0) {
            if (meta.m_diffAdded + meta.m_diffRemoved > 0) {
                b.m_title += " · +" + std::to_string(meta.m_diffAdded)
                           + " -" + std::to_string(meta.m_diffRemoved);
                if (meta.m_diffHunks > 0) {
                    b.m_title += " · " + std::to_string(meta.m_diffHunks)
                               + (meta.m_diffHunks > 1 ? " hunks" : " hunk");
                }
            } else if (createOperation) {
                b.m_title += " · 空文件";
            }
        }
        // 写操作 diff 被后端截断：计数省略之外仍明确提示「已截断」，详情/verbose
        // 始终可标后端截断原因（即便源行/500KB 超限导致没有任何 diff 行预览）。
        if (meta.m_outcome == CLFToolOutcome::Success && meta.m_diffTruncated) {
            b.m_title += " · 已截断";
            b.m_detailTruncated = true;
            b.m_detailTruncateReason = "后端截断";
        }
        // 写操作成功且后端给了 diff 预览文本 → detailed/verbose 的 copyText 用安全
        // 预览文本（经 sanitizeUntrusted），不再是原始 JSON；截断事实映射详情标记。
        if (meta.m_outcome == CLFToolOutcome::Success && !meta.m_diffLines.empty()) {
            std::string diffText;
            for (const auto& raw : meta.m_diffLines) {
                if (!diffText.empty()) diffText += "\n";
                diffText += CLFViewText::sanitizeUntrusted(raw);
            }
            if (!diffText.empty()) {
                b.m_copyText = std::move(diffText);
                // tone-aware diff 预览：后端样式与文本对齐时，added 绿 / removed 红，
                // 摘要/hunk/context 仍 Muted；copyText 保留同文案纯文本给复制/预算/旧路径。
                b.m_detailLines.clear();
                b.m_detailLines.reserve(meta.m_diffLines.size());
                const bool stylesAligned = meta.m_diffLineStyles.size() == meta.m_diffLines.size();
                int previewAdded = 0, previewRemoved = 0;
                for (std::size_t i = 0; i < meta.m_diffLines.size(); ++i) {
                    CLFViewTone tone = CLFViewTone::Muted;
                    if (stylesAligned) {
                        if (meta.m_diffLineStyles[i] == 1) tone = CLFViewTone::Added;
                        else if (meta.m_diffLineStyles[i] == 2) tone = CLFViewTone::Removed;
                    }
                    if (tone == CLFViewTone::Added) ++previewAdded;
                    else if (tone == CLFViewTone::Removed) ++previewRemoved;
                    b.m_detailLines.push_back(CLFViewLine{
                        CLFViewText::sanitizeUntrusted(meta.m_diffLines[i]), tone});
                }
                // §3.2/13小diff是高信号默认例外：仅在后端计数完整、样式对齐且
                // 预览已包含全部+/-改动（≤24）时允许compact绘制；上下文可有界
                // 省略，但不得漏掉任何改动行却冒充完整小diff。
                const int totalChanged = meta.m_diffAdded + meta.m_diffRemoved;
                b.m_compactDetailVisible = !meta.m_diffTruncated && stylesAligned
                    && meta.m_diffAdded >= 0 && meta.m_diffRemoved >= 0
                    && totalChanged > 0 && totalChanged <= CLFUiLimits::kDiffFullMaxChanged
                    && previewAdded == meta.m_diffAdded && previewRemoved == meta.m_diffRemoved;
                b.m_detailTruncated = meta.m_diffTruncated;
                if (meta.m_diffTruncated) b.m_detailTruncateReason = "后端截断";
            }
        }

        // 大 diff 紧凑折叠（设计 v1.2 §13.2；用户2026-12-17要求保留原行号文本）：
        // 后端另给了未经32行裁剪的完整预览且样式对齐时：未截断且增删计数与完整
        // 预览完全一致、C>24 才认证折叠（用完整预览替换详情，默认compact按首12/
        // 折叠提示/末6绘制）；已截断时 compact 仍只标题、不认证≤24/折叠，但
        // Ctrl+O/verbose 改用后端实际保留的未裁剪详情（不再只旧32行显示裁剪）。
        if (meta.m_outcome == CLFToolOutcome::Success
            && !meta.m_diffFullLines.empty()
            && meta.m_diffFullLineStyles.size() == meta.m_diffFullLines.size()) {
            std::vector<CLFViewLine> fullDetail;
            fullDetail.reserve(meta.m_diffFullLines.size());
            std::string fullText;
            int fullAdded = 0;
            int fullRemoved = 0;
            for (std::size_t i = 0; i < meta.m_diffFullLines.size(); ++i) {
                CLFViewTone tone = CLFViewTone::Muted;
                if (meta.m_diffFullLineStyles[i] == 1) { tone = CLFViewTone::Added; ++fullAdded; }
                else if (meta.m_diffFullLineStyles[i] == 2) { tone = CLFViewTone::Removed; ++fullRemoved; }
                const std::string safe = CLFViewText::sanitizeUntrusted(meta.m_diffFullLines[i]);
                if (!fullText.empty()) fullText += '\n';
                fullText += safe;
                fullDetail.push_back(CLFViewLine{safe, tone});
            }
            const int totalChanged = meta.m_diffAdded + meta.m_diffRemoved;
            if (meta.m_diffTruncated) {
                if (!fullText.empty()) {
                    b.m_compactDetailVisible = false;
                    b.m_compactDiffFolded = false;
                    b.m_detailLines = std::move(fullDetail);
                    b.m_copyText = std::move(fullText);
                }
            } else if (meta.m_diffAdded >= 0 && meta.m_diffRemoved >= 0
                && totalChanged > CLFUiLimits::kDiffFullMaxChanged
                && fullAdded == meta.m_diffAdded && fullRemoved == meta.m_diffRemoved
                && !fullText.empty()) {
                b.m_compactDetailVisible = false;
                b.m_compactDiffFolded = true;
                b.m_detailLines = std::move(fullDetail);
                b.m_copyText = std::move(fullText);
                b.m_detailTruncated = false;
                b.m_detailTruncateReason.clear();
            }
        }

        // typed warnings 优先；仅 typed 缺省时回退 legacy warningText 原文。
        if (!meta.m_warnings.empty()) {
            for (const auto& w : meta.m_warnings) {
                const auto warnLines = splitToneLines(
                    CLFViewText::sanitizeUntrusted(w.m_text), CLFViewTone::Warning);
                b.m_lines.insert(b.m_lines.end(), warnLines.begin(), warnLines.end());
            }
        } else if (!ev.m_warningText.empty()) {
            const auto warnLines = splitToneLines(
                CLFViewText::sanitizeUntrusted(ev.m_warningText), CLFViewTone::Warning);
            b.m_lines.insert(b.m_lines.end(), warnLines.begin(), warnLines.end());
        }

        // 只读search/list的Ctrl+O详情用后端已解析的明文content，不再把handler
        // JSON整串（含转义\n/转义控制）铺进详细视图；默认compact仍只用标题摘要。
        if ((name == "search_content" || name == "list_directory")
            && meta.m_outcome == CLFToolOutcome::Success) {
            const bool contentKnown = name == "search_content"
                ? meta.m_searchContentKnown : meta.m_listContentKnown;
            if (contentKnown) {
                b.m_copyText = CLFViewText::sanitizeUntrusted(
                    name == "search_content" ? meta.m_searchContent : meta.m_listContent);
                detailFromFacts = true;
            }
        }

        // todo_write成功簿记默认隐藏，但Ctrl+O/verbose的详情不该只是一坨handler
        // JSON：用后端已规范化的todos事实生成可读清单（仍是数据行，净化+预算）。
        if (name == "todo_write" && meta.m_outcome == CLFToolOutcome::Success
            && meta.m_todoKnown) {
            detailFromFacts = true;
            b.m_copyText.clear();
            b.m_detailLines.clear();
            auto appendTodoLine = [&](const std::string& text, CLFViewTone tone) {
                if (!b.m_copyText.empty()) b.m_copyText += '\n';
                b.m_copyText += text;
                b.m_detailLines.push_back(CLFViewLine{text, tone});
            };
            if (meta.m_todoTotalCount == 0) {
                appendTodoLine("（空清单）", CLFViewTone::Muted);
            } else {
                for (const auto& item : meta.m_todoItems) {
                    const std::string content = safeTitlePart(item.m_content);
                    std::string label = "未知状态";
                    CLFViewTone tone = CLFViewTone::Muted;
                    if (item.m_status == "completed") { label = "已完成"; tone = CLFViewTone::Success; }
                    else if (item.m_status == "in_progress") { label = "进行中"; tone = CLFViewTone::Warning; }
                    else if (item.m_status == "pending") { label = "待办"; tone = CLFViewTone::Muted; }
                    appendTodoLine(label + " · " + content, tone);
                }
                if (meta.m_todoTotalCount > static_cast<int>(meta.m_todoItems.size())) {
                    appendTodoLine("… 另有 " + std::to_string(meta.m_todoTotalCount
                                   - static_cast<int>(meta.m_todoItems.size()))
                                   + " 项未显示（详情仅保留前 50 项）", CLFViewTone::Muted);
                }
            }
        }

        if (commandFacts) {
            // 用户确认样式：主命令行→绿色结果行→浅色摘要预览。成功stdout默认
            // 显示最多kCompactCommandPreviewLines行（8），其余计数折叠提示交由
            // Renderer compact绘制；Ctrl+O/verbose仍用完整安全详情不丢。
            // 失败仍优先非空stderr，空则stdout，最多kFailurePreviewLines行首要诊断。
            if (meta.m_outcome == CLFToolOutcome::Success) {
                if (meta.m_stdoutLineCount > 0) {
                    auto outLines = nonEmptyRawLines(meta.m_stdout);
                    const std::size_t budget =
                        static_cast<std::size_t>(CLFUiLimits::kCompactCommandPreviewLines);
                    const std::size_t take = outLines.size() < budget ? outLines.size() : budget;
                    for (std::size_t i = 0; i < take; ++i) {
                        b.m_lines.push_back(CLFViewLine{
                            CLFViewText::sanitizeUntrusted(outLines[i]), CLFViewTone::Muted});
                    }
                    if (outLines.size() > take)
                        b.m_summaryHiddenLines = static_cast<int>(outLines.size() - take);
                }
            } else if (meta.m_outcome == CLFToolOutcome::Failure) {
                auto rawLines = nonEmptyRawLines(meta.m_stderr);
                if (rawLines.empty()) rawLines = nonEmptyRawLines(meta.m_stdout);
                const std::size_t budget =
                    static_cast<std::size_t>(CLFUiLimits::kFailurePreviewLines);
                const std::size_t take = rawLines.size() < budget ? rawLines.size() : budget;
                for (std::size_t i = 0; i < take; ++i) {
                    b.m_lines.push_back(CLFViewLine{
                        CLFViewText::sanitizeUntrusted(rawLines[i]), CLFViewTone::Error});
                }
                if (rawLines.size() > take)
                    b.m_summaryHiddenLines = static_cast<int>(rawLines.size() - take);
            }
        } else if (meta.m_outcome != CLFToolOutcome::Success && !meta.m_reason.empty()) {
            const CLFViewTone tone =
                (meta.m_outcome == CLFToolOutcome::Failure
                 || meta.m_outcome == CLFToolOutcome::Uncertain)
                    ? CLFViewTone::Error : CLFViewTone::Warning;
            const auto reasonLines = splitToneLines(
                CLFViewText::sanitizeUntrusted(meta.m_reason), tone);
            b.m_lines.insert(b.m_lines.end(), reasonLines.begin(), reasonLines.end());
        }
        if (meta.m_cuaStatus == "captured") {
            b.m_lines.push_back(CLFViewLine{"已捕获（不代表动作成功）", CLFViewTone::Muted});
        }
        // 非命令工具的实际 handler 耗时（后端单调毫秒）：execute_command 已在
        // 退出码后/行数前显示；其它工具统一在摘要末尾补真实耗时，-1 未知不造。
        // 错误/取消同样保留可得耗时，便于定位慢工具。
        if (name != "execute_command" && meta.m_durationMs >= 0) {
            b.m_title += " · " + formatToolDuration(meta.m_durationMs);
        }
    } else {
        if (!ev.m_warningText.empty()) {
            const std::string safeWarn = CLFViewText::sanitizeUntrusted(ev.m_warningText);
            const auto warnLines = splitToneLines(safeWarn, CLFViewTone::Warning);
            b.m_lines.insert(b.m_lines.end(), warnLines.begin(), warnLines.end());
        }
        if (!ev.m_ok) {
            // 过渡 fallback：无 typed outcome 时用 legacy displayError（或原始 summary）
            // 作为失败诊断数据行；仅净化不改写语义。
            const std::string& diagnosticRaw =
                !ev.m_displayError.empty() ? ev.m_displayError : ev.m_summary;
            if (!diagnosticRaw.empty()) {
                const std::string safe = CLFViewText::sanitizeUntrusted(diagnosticRaw);
                const auto diagLines = splitToneLines(safe, CLFViewTone::Error);
                b.m_lines.insert(b.m_lines.end(), diagLines.begin(), diagLines.end());
            }
        }
    }
    if (!ev.m_summary.empty() && b.m_copyText.empty() && !detailFromFacts) {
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
        case CLFEventType::TurnError: return onTurnError(ev);
        case CLFEventType::ToolStarted: return onToolStarted(ev);
        case CLFEventType::ToolFinished: return onToolFinished(ev);
        default: return {};
    }
}

} // namespace CLF::CLFView
