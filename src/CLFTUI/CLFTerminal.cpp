// CLFTerminal.cpp — ICLFOutput 实现 (FTXUI 驱动)
#include "CLFTUI/CLFTerminal.hpp"
#include <algorithm>
#include <cctype>
#include "CLFTUI/CLFAnsi.hpp"
#include "CLFTUI/CLFAnsiParser.hpp"
#include "CLFTypes/CLFTextUtil.hpp"
// （平台层收敛 2026-09-23：原 windows.h include 为死 include——全文件零
// Windows 符号使用，已删）

namespace CLF::CLFTUI {
using CLF::CLFCore::CLFTextUtil;   // A2

using namespace ftxui;

namespace {

// 取首行，超过 maxBytes 截断加 "…"（A2：回退循环 → CLFTextUtil::utf8SafeHead）
std::string firstLineCapped(const std::string& text, size_t maxBytes) {
    std::string first = text.substr(0, text.find('\n'));
    return CLFTextUtil::utf8SafeHead(first, maxBytes);
}

} // anonymous namespace

// ========== 静态工具 (委托 CLFAnsi) ==========

void CLFTerminal::enableAnsi() { CLFAnsi::enable(); }
std::string CLFTerminal::cyan(const std::string& s)  { return CLFAnsi::cyan(s); }
std::string CLFTerminal::cyanLight(const std::string& s) { return CLFAnsi::cyanLight(s); }
std::string CLFTerminal::red(const std::string& s)   { return CLFAnsi::red(s); }
std::string CLFTerminal::gray(const std::string& s)  { return CLFAnsi::gray(s); }
std::string CLFTerminal::bold(const std::string& s)  { return CLFAnsi::bold(s); }
int CLFTerminal::getTerminalHeight() { return CLFAnsi::terminalHeight(); }
int CLFTerminal::getTerminalWidth()  { return CLFAnsi::terminalWidth(); }
std::string CLFTerminal::diagnosticInfo() {
    return "终端: 高" + std::to_string(getTerminalHeight())
         + " x 宽" + std::to_string(getTerminalWidth())
         + ", ANSI: " + (CLFAnsi::isEnabled() ? "开" : "关");
}

// ========== FTXUI 核心 ==========

CLFTerminal::~CLFTerminal() {
    if (m_screen) m_screen->ExitLoopClosure()();
}

void CLFTerminal::requestRefresh() {
    if (m_screen) m_screen->PostEvent(Event::Custom);
}

void CLFTerminal::setStatusKind(ICLFOutput::StatusKind kind) {
    {
        std::lock_guard lock(m_mutex);
        m_statusKind = kind;
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

void CLFTerminal::showFoldedBlock(const std::string& summary,
                                  const std::vector<std::string>& lines) {
    {
        std::lock_guard lock(m_mutex);
        m_foldedSummary = summary;
        m_foldedLines   = lines;
        m_foldedExpanded = false;  // 新折叠块默认收起
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

void CLFTerminal::toggleFoldedBlock() {
    {
        std::lock_guard lock(m_mutex);
        m_foldedExpanded = !m_foldedExpanded;
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

// ---- 线程安全快照 ----

CLFTerminal::ContentSnapshot CLFTerminal::contentSnapshot() const {
    std::lock_guard lock(m_mutex);
    // 思考缓冲按换行切割（A2：切分循环 → CLFTextUtil::splitLines，语义一致）
    std::vector<std::string> thinkLines =
        CLFTextUtil::splitLines(m_thinkingBuffer, /*keepEmpty=*/false);
    int elapsed = m_thinkingElapsed;
    if (m_thinkingActive) {
        elapsed = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - m_thinkingStart).count());
    }
    std::vector<std::string> linesSnap = m_contentBuffer;
    auto stylesSnap = m_lineStyles;
    if (!m_viewLines.empty()) {
        linesSnap.insert(linesSnap.end(), m_viewLines.begin(), m_viewLines.end());
    }
    stylesSnap.resize(linesSnap.size(), 0);
    std::vector<std::string> progressSnap;
    {
        std::lock_guard plock(m_progressMutex);
        progressSnap = m_progressLines;
    }
    return {std::move(linesSnap), m_pendingLine, std::move(stylesSnap), m_statusText, m_statusKind,
            std::move(progressSnap), std::move(thinkLines), m_thinkingActive, m_thinkingBytes,
            elapsed, m_confirmActive, m_confirmPrompt, m_confirmOpts, m_confirmSel,
            m_questionMode, m_questionMulti, m_questionTyping,
            m_permissionChoices.size() > 1 &&
                m_permissionChoices[1] == CLF::CLFCore::CLFInteractionChoice::AllowSession,
            m_questionHeader, m_questionTypingBuffer, m_confirmDescriptions,
            m_questionChecked, m_confirmHint,
            m_foldedSummary, m_foldedLines, m_foldedExpanded};
}

// ---- ICLFOutput 实现 ----

void CLFTerminal::emitContent(const std::string& text) {
    notifyActivity();  // A5 ⑨：模型内容输出 = 活动信号（静默判定重置）
    {
        std::lock_guard lock(m_mutex);
        if (m_commandCaptureActive) {
            // 命令响应（含 /help 受控 SGR / /tasks 多行）：原样暂存，不进入
            // m_contentBuffer/m_pendingLine（避免与模型流式行/transcript 顺序混排）。
            for (char c : text) {
                if (c == '\r') continue;
                if (c == '\n') {
                    m_commandCaptureLines.push_back(m_commandCapturePending);
                    m_commandCapturePending.clear();
                } else {
                    m_commandCapturePending += c;
                }
            }
            goto enriched_refresh_only;
        }
        if (!text.empty() && m_thinkingActive) {
            m_thinkingActive = false;
            m_thinkingElapsed = static_cast<int>(
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::steady_clock::now() - m_thinkingStart).count());
        }
        for (char c : text) {
            // 转义过滤（2026-09-08 修复 v3）：原逻辑剥离一切 ANSI 序列——
            // CLFAnsi 生成的样式转义也被剥，内容流永远无色。改为 SGR 白名单：
            // 受控 SGR（\033[...m）保留进内容流（渲染层 CLFAnsiParser 分段着色），
            // 其他序列（OSC 标题/光标定位等，模型输出可能携带）仍剥离。
            // 缓冲跨调用保持（m_ansiBuf 成员）：流式 chunk 边界切在转义中间时
            // 序列仍能完整拼合判定。
            if (!m_ansiBuf.empty()) {
                m_ansiBuf += c;
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c < 0x20) {
                    if (CLFAnsiParser::isSgrSequence(m_ansiBuf))
                        m_pendingLine += m_ansiBuf;
                    m_ansiBuf.clear();
                }
                continue;
            }
            if (c == '\033') { m_ansiBuf += c; continue; }
            if (c == '\r') continue;
            if (c == '\n') {
                // 行完成 → 检查是否属于表格块
                auto trimmed = m_pendingLine;
                size_t start = trimmed.find_first_not_of(" \t");
                if (start != std::string::npos) trimmed = trimmed.substr(start);
                if (!trimmed.empty() && trimmed[0] == '|') {
                    m_tableBuffer.push_back(m_pendingLine);
                } else {
                    if (!m_tableBuffer.empty()) flushTable();
                    m_contentBuffer.push_back(m_pendingLine);
                    m_lineStyles.push_back(0);
                }
                m_pendingLine.clear();
            } else {
                m_pendingLine += c;
            }
        }
    }
enriched_refresh_only:
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

void CLFTerminal::beginCommandCapture() {
    std::lock_guard lock(m_mutex);
    m_commandCaptureActive = true;
    m_commandCapturePending.clear();
    m_commandCaptureLines.clear();
}

std::vector<std::string> CLFTerminal::endCommandCapture() {
    std::vector<std::string> out;
    {
        std::lock_guard lock(m_mutex);
        if (!m_commandCaptureActive) return out;
        if (!m_commandCapturePending.empty()) {
            m_commandCaptureLines.push_back(std::move(m_commandCapturePending));
            m_commandCapturePending.clear();
        }
        out.swap(m_commandCaptureLines);
        m_commandCaptureActive = false;
    }
    return out;
}

void CLFTerminal::flushTable() {
    if (m_tableBuffer.empty()) return;

    // ① 解析每行 → cells
    std::vector<std::vector<std::string>> rows;
    size_t maxCols = 0;
    for (const auto& line : m_tableBuffer) {
        std::vector<std::string> cells;
        size_t pos = 0;
        // 跳过前导空白和首个 |
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        if (pos < line.size() && line[pos] == '|') ++pos;

        std::string cell;
        while (pos < line.size()) {
            if (line[pos] == '|') {
                // trim tail spaces
                while (!cell.empty() && (cell.back() == ' ' || cell.back() == '\t'))
                    cell.pop_back();
                cells.push_back(cell);
                cell.clear();
            } else {
                cell += line[pos];
            }
            ++pos;
        }
        // 行尾残余（没有闭合 |）
        while (!cell.empty() && (cell.back() == ' ' || cell.back() == '\t'))
            cell.pop_back();
        if (!cell.empty()) cells.push_back(cell);

        size_t nCols = cells.size();
        rows.push_back(std::move(cells));
        if (nCols > maxCols) maxCols = nCols;
    }

    // ② 计算每列最大显示宽度（A2：cjkWidth lambda → CLFTextUtil::displayWidth，
    // 与 SelectionModel 两套等价实现合并）
    std::vector<int> colWidths(maxCols, 0);
    for (const auto& row : rows) {
        for (size_t j = 0; j < row.size(); ++j) {
            int w = CLFTextUtil::displayWidth(row[j]);
            if (w > colWidths[j]) colWidths[j] = w;
        }
    }

    // ③ 生成对齐行，推入 contentBuffer
    for (const auto& row : rows) {
        std::string aligned = "|";
        for (size_t j = 0; j < maxCols; ++j) {
            std::string cell = (j < row.size()) ? row[j] : "";
            int cellW = CLFTextUtil::displayWidth(cell);
            int pad = (j < colWidths.size()) ? colWidths[j] - cellW : 0;
            if (pad < 0) pad = 0;  // 防御：UTF-8 宽度估算不应为负
            if (pad > 0) cell.append(pad, ' ');
            aligned += " " + cell + " |";
        }
        m_contentBuffer.push_back(aligned);
        m_lineStyles.push_back(0);
    }
    m_tableBuffer.clear();
}

void CLFTerminal::emitRaw(const std::string& data) {
    notifyActivity();  // A5 ⑨
    {
        std::lock_guard lock(m_mutex);
        // flush m_pendingLine (切换输出模式, 防混合)
        if (!m_pendingLine.empty()) {
            m_contentBuffer.push_back(m_pendingLine);
            m_pendingLine.clear();
        }
        for (char c : data) {
            if (c == '\r') continue;
            if (c == '\n') {
                m_contentBuffer.push_back(m_pendingLine);
                m_lineStyles.push_back(0); // Normal
                m_pendingLine.clear();
            } else {
                m_pendingLine += c;
            }
        }
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

void CLFTerminal::setStatus(const std::string& title, int cur, int total) {
    {
        std::lock_guard lock(m_mutex);
        m_statusHold = false;   // W6：权威设置路径解除 hold（TurnGuard 清状态也走此）
        if (title.empty()) {
            m_statusText.clear();
        } else if (cur >= 0 && total > 0) {
            m_statusText = title + " (" + std::to_string(cur) + "/"
                         + std::to_string(total) + ")";
        } else {
            m_statusText = title;
        }
    }
    requestRefresh();
}

void CLFTerminal::emitStyledLine(const std::string& line, LineStyle style) {
    notifyActivity();  // A5 ⑨
    {
        std::lock_guard lock(m_mutex);
        m_contentBuffer.push_back(line);
        m_lineStyles.push_back(static_cast<uint8_t>(style));
    }
    // 不主动 refresh，由后续 emitContent 顺带刷新
}

void CLFTerminal::setStatusTextOnly(const std::string& title) {
    {
        std::lock_guard lock(m_mutex);
        if (m_statusHold) return;   // W6：hold 期间忽略（"⏹ 中断中…" 不被覆盖）
        m_statusText = title;
    }
    // 不调 requestRefresh，由其他 emitContent 调用顺便刷新
}

void CLFTerminal::setStatusHold(bool hold) {
    std::lock_guard lock(m_mutex);
    m_statusHold = hold;
}

void CLFTerminal::showProgress(const std::vector<std::string>& lines) {
    notifyActivity();  // A5 ⑨：工具进度 = 活动信号（工具执行期无流式输出）
    {
        std::lock_guard lock(m_progressMutex);
        m_progressLines = lines;
    }
    // 不主动刷新，由 emitContent 顺带刷新
}

void CLFTerminal::finishProgress(const std::string& summary) {
    notifyActivity();  // A5 ⑨
    // rich 视图模式：每个工具卡已由 Projector 正式摘要呈现，legacy 批量摘要
    // "● thought ... ↳ tool" 不再写入基础缓冲（否则它排在全部 view 行之前，
    // 造成上一轮进度出现在更早用户消息上方的时序倒置）。仅清 progress。
    if (!summary.empty() && !m_richViewEnabled.load()) {
        emitContent(summary);
    }
    {
        std::lock_guard lock(m_progressMutex);
        m_progressLines.clear();
    }
    if (m_richViewEnabled.load()) {
        if (!m_refreshPending.exchange(true)) requestRefresh();
    }
    // legacy：空摘要不调 refresh，由后续 emitContent 顺带刷新
}

bool CLFTerminal::confirm(const std::string& prompt) {
    CLF::CLFCore::CLFInteractionPrompt request;
    request.m_prompt = prompt;
    return interactWithTimeout(request, std::chrono::hours(24)).m_choice ==
           CLF::CLFCore::CLFInteractionChoice::AllowOnce;
}

bool CLFTerminal::confirmWithTimeout(const std::string& prompt,
                                     std::chrono::milliseconds timeout) {
    CLF::CLFCore::CLFInteractionPrompt request;
    request.m_prompt = prompt;
    return interactWithTimeout(request, timeout).m_choice ==
           CLF::CLFCore::CLFInteractionChoice::AllowOnce;
}

CLF::CLFCore::CLFInteractionResult CLFTerminal::finishInteractionAndWake(
    const CLF::CLFCore::CLFInteractionResult& result, bool) {
    {
        std::lock_guard confirmLock(m_confirmMutex);
        std::lock_guard stateLock(m_mutex);
        m_interactionResult = result;
        m_confirmResult = result.m_choice == CLF::CLFCore::CLFInteractionChoice::AllowOnce ||
                          result.m_choice == CLF::CLFCore::CLFInteractionChoice::AllowSession;
        m_confirmActive = false;
    }
    m_confirmCv.notify_one();
    requestRefresh();
    return result;
}

CLF::CLFCore::CLFInteractionResult CLFTerminal::interactWithTimeout(
    const CLF::CLFCore::CLFInteractionPrompt& prompt,
    std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> confirmLock(m_confirmMutex);
    if (!m_screen) return {CLF::CLFCore::CLFInteractionChoice::Deny, "", {}};
    {
        std::lock_guard stateLock(m_mutex);
        m_confirmPrompt = prompt.m_prompt;
        m_confirmOpts.clear();
        m_confirmDescriptions.clear();
        m_permissionChoices.clear();
        m_confirmSel = 0;
        m_confirmResult = false;
        m_interactionResult = {CLF::CLFCore::CLFInteractionChoice::Deny, "", {}};
        m_questionMode = prompt.m_question;
        m_questionMulti = prompt.m_question && prompt.m_multiSelect;
        m_questionAllowFreeText = prompt.m_question && prompt.m_allowFreeText;
        m_questionHeader = prompt.m_question ? prompt.m_header : "";
        m_questionTypingBuffer.clear();
        m_questionTyping = false;
        m_questionHasOptions = prompt.m_question && !prompt.m_options.empty();
        m_confirmHint.clear();
        m_questionChecked.clear();
        if (!prompt.m_question) {
            m_confirmOpts.push_back("本次允许");
            m_permissionChoices.push_back(CLF::CLFCore::CLFInteractionChoice::AllowOnce);
            if (prompt.m_allowSession) {
                m_confirmOpts.push_back("确认，本会话此类不再询问");
                m_permissionChoices.push_back(CLF::CLFCore::CLFInteractionChoice::AllowSession);
            }
            m_confirmOpts.push_back("拒绝");
            m_permissionChoices.push_back(CLF::CLFCore::CLFInteractionChoice::Deny);
            m_confirmDescriptions.assign(m_confirmOpts.size(), "");
            m_questionChecked.assign(m_confirmOpts.size(), false);
        } else {
            for (const auto& option : prompt.m_options) {
                m_confirmOpts.push_back(option.m_label);
                m_confirmDescriptions.push_back(option.m_description);
            }
            if (!prompt.m_options.empty() && prompt.m_allowFreeText) {
                m_confirmOpts.push_back("Chat about this…");
                m_confirmDescriptions.push_back("自行输入回答（不选普通选项）");
            }
            m_questionChecked.assign(m_confirmOpts.size(), false);
            // 无 options：直接显示自由文本输入框（一个输入框模式）
            m_questionTyping = !m_questionHasOptions;
        }
        m_confirmActive = true;
    }
    requestRefresh();
    const bool got = m_confirmCv.wait_for(confirmLock, timeout, [this] {
        std::lock_guard stateLock(m_mutex);
        return !m_confirmActive;
    });
    CLF::CLFCore::CLFInteractionResult result;
    {
        std::lock_guard stateLock(m_mutex);
        if (!got) {
            m_confirmActive = false;
            m_interactionResult = {CLF::CLFCore::CLFInteractionChoice::Timeout, "", {}};
        }
        result = m_interactionResult;
        m_confirmPrompt.clear();
        m_confirmOpts.clear();
        m_confirmDescriptions.clear();
        m_questionHeader.clear();
        m_questionTyping = false;
        m_questionTypingBuffer.clear();
        m_confirmHint.clear();
        m_questionChecked.clear();
        m_permissionChoices.clear();
    }
    confirmLock.unlock();
    requestRefresh();
    return result;
}

void CLFTerminal::submitConfirm(bool accepted) {
    submitInteraction(accepted ? CLF::CLFCore::CLFInteractionChoice::AllowOnce
                               : CLF::CLFCore::CLFInteractionChoice::Deny);
}

void CLFTerminal::submitInteraction(CLF::CLFCore::CLFInteractionChoice choice) {
    CLF::CLFCore::CLFInteractionResult result;
    result.m_choice = choice;
    finishInteractionAndWake(result);
}

bool CLFTerminal::isQuestionActive() const {
    std::lock_guard lock(m_mutex);
    return m_confirmActive && m_questionMode;
}

bool CLFTerminal::isQuestionTyping() const {
    std::lock_guard lock(m_mutex);
    return m_confirmActive && m_questionMode && m_questionTyping;
}

void CLFTerminal::leaveQuestionTyping() {
    {
        std::lock_guard lock(m_mutex);
        if (!m_questionMode || !m_questionHasOptions) return;
        m_questionTyping = false;
        m_questionTypingBuffer.clear();
        m_confirmHint.clear();
    }
    requestRefresh();
}

bool CLFTerminal::handleInteractionKey(const ftxui::Event& e) {
    using Choice = CLF::CLFCore::CLFInteractionChoice;
    CLF::CLFCore::CLFInteractionResult done;
    bool hasDone = false;
    bool changed = false;
    {
        std::lock_guard lock(m_mutex);
        if (!m_confirmActive) return false;
        if (m_questionMode && m_questionTyping) {
            if (e == ftxui::Event::Return) {
                // 仅按 ASCII 空白判空：不能把 UTF-8 中文答非空白字节误判为空白
                const bool blank = std::all_of(m_questionTypingBuffer.begin(), m_questionTypingBuffer.end(),
                    [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
                if (!blank) {
                    done = {Choice::Answered, m_questionTypingBuffer, {}};
                    hasDone = true;
                }
            } else if (e == ftxui::Event::Backspace) {
                auto& s = m_questionTypingBuffer;
                while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0u) == 0x80u) s.pop_back();
                if (!s.empty()) s.pop_back();
                changed = true;
            } else if (e.is_character()) {
                const std::string ch = e.character();
                if (ch.size() > 0 && ch[0] != '\r' && ch[0] != '\n') {
                    m_questionTypingBuffer += ch;
                    changed = true;
                }
            }
            if (changed) requestRefresh();
            if (hasDone) goto wake;
            return true;
        }
        if (e == ftxui::Event::ArrowLeft || e == ftxui::Event::ArrowUp) {
            if (!m_confirmOpts.empty()) {
                m_confirmSel = (m_confirmSel + static_cast<int>(m_confirmOpts.size()) - 1) %
                               static_cast<int>(m_confirmOpts.size());
                m_confirmHint.clear();
                changed = true;
            }
            if (changed) requestRefresh();
            return true;
        }
        if (e == ftxui::Event::ArrowRight || e == ftxui::Event::ArrowDown) {
            if (!m_confirmOpts.empty()) {
                m_confirmSel = (m_confirmSel + 1) % static_cast<int>(m_confirmOpts.size());
                m_confirmHint.clear();
                changed = true;
            }
            if (changed) requestRefresh();
            return true;
        }
        if (m_questionMode) {
            const int realOptions = m_questionHasOptions ?
                static_cast<int>(m_confirmOpts.size()) -
                    (m_questionAllowFreeText ? 1 : 0) : 0;
            if (e == ftxui::Event::Character(" ") && m_questionMulti && m_confirmSel < realOptions) {
                m_questionChecked[m_confirmSel] = !m_questionChecked[m_confirmSel];
                m_confirmHint.clear();
                return requestRefresh(), true;
            }
            if (e == ftxui::Event::Return) {
                if (m_questionHasOptions && m_questionAllowFreeText &&
                    m_confirmSel == static_cast<int>(m_confirmOpts.size()) - 1) {
                    m_questionTyping = true;
                    m_questionTypingBuffer.clear();
                    m_confirmHint.clear();
                    m_questionChecked.assign(m_questionChecked.size(), false);
                    requestRefresh();
                    return true;
                }
                if (m_questionMulti) {
                    std::vector<std::string> selected;
                    for (int i = 0; i < realOptions && i < static_cast<int>(m_questionChecked.size()); ++i)
                        if (m_questionChecked[i]) selected.push_back(m_confirmOpts[i]);
                    if (selected.empty()) {
                        m_confirmHint = "请至少选择一项（Space 勾选，再按 Enter 提交）";
                        requestRefresh();
                        return true;
                    }
                    done = {Choice::Answered, "", selected};
                    hasDone = true;
                } else if (m_confirmSel >= 0 && m_confirmSel < realOptions) {
                    done = {Choice::Answered, "", {m_confirmOpts[m_confirmSel]}};
                    hasDone = true;
                }
            }
        } else if (e == ftxui::Event::Return) {
            if (m_confirmSel >= 0 && m_confirmSel < static_cast<int>(m_permissionChoices.size())) {
                done = {m_permissionChoices[m_confirmSel], "", {}};
                hasDone = true;
            }
        }
    }
 wake:
    if (hasDone) {
        finishInteractionAndWake(done);
        return true;
    }
    return true;
}

void CLFTerminal::onInterrupt(std::function<void()> cb) {
    m_interruptCb = std::move(cb);
}

// ============================================================================
// C4 窄操作（2026-09-07）：状态封装后的外部访问收敛点
// ============================================================================

void CLFTerminal::clearContent() {
    // 启动重置（CLFRepl::run 构造时调用）：清残留内容缓冲与待写行
    m_contentBuffer.clear();
    m_pendingLine.clear();
    m_viewLines.clear();
    m_commandCaptureActive = false;
    m_commandCapturePending.clear();
    m_commandCaptureLines.clear();
}

void CLFTerminal::setViewTranscript(std::vector<std::string> lines) {
    {
        std::lock_guard lock(m_mutex);
        m_viewLines = std::move(lines);
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

void CLFTerminal::clearViewTranscript() {
    {
        std::lock_guard lock(m_mutex);
        m_viewLines.clear();
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

std::size_t CLFTerminal::viewTranscriptLineCount() const {
    std::lock_guard lock(m_mutex);
    return m_viewLines.size();
}

bool CLFTerminal::consumeRefreshPending() {
    return m_refreshPending.exchange(false);
}

void CLFTerminal::interruptFromUi() {
    if (m_interruptCb) m_interruptCb();
}

void CLFTerminal::emitError(const std::string& msg) {
    notifyActivity();  // A5 ⑨
    // P0-1: 错误折叠摘要 = 首行 + 截断（dsh "错误首行即摘要"模式）
    emitContent(red("✗ ") + firstLineCapped(msg, 200));
}

// ---- 思考内容（与 emitContent 分离，UI 层 Ctrl+O 折叠/展开） ----

void CLFTerminal::appendThinking(const std::string& text) {
    notifyActivity();  // A5 ⑨：思考内容 = 活动信号（深度思考期非静默）
    {
        std::lock_guard lock(m_mutex);
        if (m_thinkingBuffer.empty())
            m_thinkingStart = std::chrono::steady_clock::now();
        m_thinkingBuffer += text;
        m_thinkingBytes += text.size();
        m_thinkingActive = true;
    }
    if (!m_refreshPending.exchange(true))
        requestRefresh();
}

void CLFTerminal::clearThinking() {
    {
        std::lock_guard lock(m_mutex);
        m_thinkingBuffer.clear();
        m_thinkingBytes = 0;
        m_thinkingActive = false;
    }
}

} // namespace CLF::CLFTUI
