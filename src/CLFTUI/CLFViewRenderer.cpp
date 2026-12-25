// CLFViewRenderer.cpp — 类型化视图块 → 带语义 tone 的纯文本行实现

#include "CLFTUI/CLFViewRenderer.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "CLFTUI/CLFViewStore.hpp"
#include "CLFView/CLFViewText.hpp"
#include "CLFView/CLFViewToolOutcome.hpp"

namespace CLF::CLFTUI {

using namespace CLF::CLFView;

namespace {

CLFViewTone toneForStatus(CLFViewBlockStatus status) {
    switch (status) {
        case CLFViewBlockStatus::Ok:
            return CLFViewTone::Success;
        case CLFViewBlockStatus::Failed:
            return CLFViewTone::Error;
        case CLFViewBlockStatus::Cancelled:
        case CLFViewBlockStatus::Interrupted:
        case CLFViewBlockStatus::Uncertain:
        case CLFViewBlockStatus::DispatchedUnverified:
        case CLFViewBlockStatus::Partial:
            return CLFViewTone::Warning;
        case CLFViewBlockStatus::Notice:
            return CLFViewTone::Muted;
        case CLFViewBlockStatus::Streaming:
        case CLFViewBlockStatus::Running:
            return CLFViewTone::Normal;
    }
    return CLFViewTone::Normal;
}

std::string asciiizeTitle(const std::string& title) {
    struct Mapping { const char* glyph; const char* ascii; };
    static const Mapping kMappings[] = {
        {"⚙", "[tool]"},
        {"✓", "[OK]"},
        {"✗", "[FAIL]"},
        {"⏹", "[STOP]"},
        {"↗", "[sent-unverified]"},
        {"◐", "[partial]"}
    };
    for (const auto& m : kMappings) {
        const std::string g(m.glyph);
        if (title.rfind(g, 0) == 0) {
            return std::string(m.ascii) + title.substr(g.size());
        }
    }
    return title;
}

std::vector<std::string> splitRawLines(const std::string& text) {
    std::vector<std::string> out;
    if (text.empty()) return out;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::size_t end = nl == std::string::npos ? text.size() : nl;
        out.push_back(text.substr(pos, end - pos));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

// 大 diff 紧凑折叠（设计 v1.2 §13.2）：C>24 的完整预览只取前12个改动行、
// 折叠提示与末6个改动行；行文本原样保留（含数字行号）与Added/Removed tone。
// 仅默认compact调用；detailed/verbose仍走完整m_detailLines。
std::vector<CLFViewLine> compactFoldedDiff(const std::vector<CLFViewLine>& detailLines) {
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < detailLines.size(); ++i) {
        if (detailLines[i].m_tone == CLFViewTone::Added
            || detailLines[i].m_tone == CLFViewTone::Removed) {
            changed.push_back(i);
        }
    }
    const int total = static_cast<int>(changed.size());
    if (total <= CLFUiLimits::kDiffFullMaxChanged) return detailLines;

    const int head = std::min(CLFUiLimits::kDiffHeadChanged, total);
    const int tail = std::min(CLFUiLimits::kDiffTailChanged, total - head);
    const int folded = total - head - tail;
    std::vector<CLFViewLine> out;
    out.reserve(static_cast<std::size_t>(head + tail + 1));
    for (int i = 0; i < head; ++i) out.push_back(detailLines[changed[static_cast<std::size_t>(i)]]);
    if (folded > 0) {
        out.push_back(CLFViewLine{"… 折叠 " + std::to_string(folded)
                                      + " 行改动 · Ctrl+O 查看详情",
                                  CLFViewTone::Muted});
    }
    for (int i = total - tail; i < total; ++i) {
        out.push_back(detailLines[changed[static_cast<std::size_t>(i)]]);
    }
    return out;
}

std::string spacesOfWidth(int width) {
    return width > 0 ? std::string(static_cast<std::size_t>(width), ' ') : std::string();
}

void appendStyled(std::vector<CLFViewRenderedLine>& out, const std::string& rawContent,
                  const std::string& firstPrefix, CLFViewTone tone,
                  const CLFViewRenderOptions& options) {
    const int width = options.m_width > 0 ? options.m_width : 80;
    const int prefixW = CLFViewText::displayWidth(firstPrefix);
    const int avail = std::max(1, width - prefixW);

    if (!options.m_detailed) {
        const std::string body = CLFViewText::truncateToWidth(rawContent, avail);
        out.push_back(CLFViewRenderedLine{firstPrefix + body, tone});
        return;
    }

    if (rawContent.empty()) {
        out.push_back(CLFViewRenderedLine{firstPrefix, tone});
        return;
    }
    const std::vector<std::string> wrapped = CLFViewText::wrapToWidth(rawContent, avail);
    const std::string contPrefix = spacesOfWidth(prefixW);
    for (std::size_t i = 0; i < wrapped.size(); ++i) {
        out.push_back(CLFViewRenderedLine{
            (i == 0 ? firstPrefix : contPrefix) + wrapped[i], tone});
    }
}

bool isMarkdownFenceLine(const std::string& line) {
    std::size_t p = 0;
    while (p < line.size() && p < 3u && line[p] == ' ') ++p;
    return line.compare(p, 3, "```") == 0;
}

// 轻量Markdown显示降噪（只影响富视图绘制，copyText原样保留）：ATX标题去掉前导
// '## '；成对 **强调** 去掉星号；反引号内联代码与```围栏代码块内容绝不改。
std::string simplifyMarkdownInline(const std::string& raw) {
    int strongMarks = 0;
    bool inlineCode = false;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '`') { inlineCode = !inlineCode; continue; }
        if (!inlineCode && raw[i] == '*' && i + 1 < raw.size() && raw[i + 1] == '*') {
            ++strongMarks; ++i;
        }
    }
    const bool removeStrong = strongMarks >= 2 && (strongMarks % 2) == 0;
    std::string out;
    out.reserve(raw.size());
    inlineCode = false;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '`') {
            inlineCode = !inlineCode;   // 内联代码去掉反引号装饰，内容逐字保留
            continue;
        }
        if (removeStrong && !inlineCode && raw[i] == '*' && i + 1 < raw.size() && raw[i + 1] == '*') {
            ++i;   // 跳过成对强强调标记，文字保留
            continue;
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string simplifyMarkdownLine(const std::string& raw) {
    std::size_t lead = 0;
    while (lead < raw.size() && lead < 4u && raw[lead] == ' ') ++lead;
    if (lead <= 3u) {
        std::size_t h = lead;
        while (h < raw.size() && raw[h] == '#' && h - lead < 6u) ++h;
        const std::size_t hashes = h - lead;
        if (hashes >= 1u && h < raw.size() && (raw[h] == ' ' || raw[h] == '\t')) {
            std::size_t start = h;
            while (start < raw.size() && (raw[start] == ' ' || raw[start] == '\t')) ++start;
            std::string content = raw.substr(start);
            while (!content.empty() && (content.back() == ' ' || content.back() == '\t')) content.pop_back();
            // 可选闭合#仅当其前有空白；保留正文中的C#等。
            std::size_t end = content.size();
            while (end > 0 && content[end - 1] == '#') --end;
            if (end < content.size() && (end == 0 || content[end - 1] == ' ' || content[end - 1] == '\t')) {
                while (end > 0 && (content[end - 1] == ' ' || content[end - 1] == '\t')) --end;
                content.resize(end);
            }
            return simplifyMarkdownInline(content);
        }
    }
    return simplifyMarkdownInline(raw);
}

// Markdown管道表行：首尾|，内部单元格；转义\|按字面保留。
bool splitMarkdownTableRow(const std::string& raw, std::vector<std::string>& cells) {
    std::size_t b = 0, e = raw.size();
    while (b < e && (raw[b] == ' ' || raw[b] == '\t')) ++b;
    while (e > b && (raw[e - 1] == ' ' || raw[e - 1] == '\t')) --e;
    if (e - b < 2u || raw[b] != '|' || raw[e - 1] != '|') return false;
    cells.clear();
    std::string cur;
    for (std::size_t i = b + 1; i + 1 < e; ++i) {
        if (raw[i] == '\\' && i + 2 < e && raw[i + 1] == '|') {
            cur.push_back('|'); ++i; continue;
        }
        if (raw[i] == '|') {
            while (!cur.empty() && (cur.front() == ' ' || cur.front() == '\t')) cur.erase(cur.begin());
            while (!cur.empty() && (cur.back() == ' ' || cur.back() == '\t')) cur.pop_back();
            cells.push_back(std::move(cur)); cur.clear();
        } else cur.push_back(raw[i]);
    }
    while (!cur.empty() && (cur.front() == ' ' || cur.front() == '\t')) cur.erase(cur.begin());
    while (!cur.empty() && (cur.back() == ' ' || cur.back() == '\t')) cur.pop_back();
    cells.push_back(std::move(cur));
    return !cells.empty();
}

bool isMarkdownTableSeparator(const std::vector<std::string>& cells) {
    if (cells.empty()) return false;
    for (const auto& cell : cells) {
        if (cell.empty()) return false;
        std::size_t i = 0; bool dash = false;
        if (cell[i] == ':') ++i;
        while (i < cell.size() && cell[i] == '-') { ++i; dash = true; }
        if (i < cell.size() && cell[i] == ':') ++i;
        if (i != cell.size() || !dash) return false;
    }
    return true;
}

std::string formatMarkdownTableRow(const std::vector<std::string>& cells) {
    std::string out;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i) out += "  │  ";
        out += simplifyMarkdownInline(cells[i]);
    }
    return out;
}

// 助手Markdown的保守显示清理（只返回绘制副本，不碰copyText原文）：
// 围栏代码块原样；ATX标题/强强调/内联代码标记降噪；简单管道表去边框与
// ---|---分隔行、保留“列  │  列”布局和表头Muted。未识别结构原样保留。
std::vector<CLFViewLine> simplifyAssistantMarkdown(const std::vector<CLFViewLine>& rawLines) {
    std::vector<CLFViewLine> out;
    out.reserve(rawLines.size());
    bool inFence = false;
    for (std::size_t i = 0; i < rawLines.size(); ++i) {
        const CLFViewLine& raw = rawLines[i];
        if (isMarkdownFenceLine(raw.m_text)) {
            inFence = !inFence;
            out.push_back(raw);
            continue;
        }
        if (!inFence) {
            std::vector<std::string> head;
            if (splitMarkdownTableRow(raw.m_text, head) && i + 1 < rawLines.size()) {
                std::vector<std::string> sep;
                if (splitMarkdownTableRow(rawLines[i + 1].m_text, sep)
                    && sep.size() == head.size() && isMarkdownTableSeparator(sep)) {
                    out.push_back(CLFViewLine{formatMarkdownTableRow(head), CLFViewTone::Muted});
                    i += 2;
                    for (; i < rawLines.size(); ++i) {
                        std::vector<std::string> row;
                        if (isMarkdownFenceLine(rawLines[i].m_text)
                            || !splitMarkdownTableRow(rawLines[i].m_text, row)) {
                            --i;   // 当前行不是表体，交还外层循环正常处理
                            break;
                        }
                        out.push_back(CLFViewLine{formatMarkdownTableRow(row), rawLines[i].m_tone});
                    }
                    continue;
                }
            }
        }
        const std::string text = inFence ? raw.m_text : simplifyMarkdownLine(raw.m_text);
        out.push_back(CLFViewLine{text, raw.m_tone});
    }
    return out;
}

// 把一段已经是纯文本的安全内容按行追加（用户/助手正文用）。
void appendBodyLines(std::vector<CLFViewRenderedLine>& out,
                     const std::vector<CLFViewLine>& lines,
                     const std::string& fallbackText,
                     const std::string& prefix,
                     CLFViewTone defaultTone,
                     const CLFViewRenderOptions& options) {
    if (!lines.empty()) {
        for (const auto& line : lines) {
            appendStyled(out, line.m_text, prefix, line.m_tone == CLFViewTone::Normal ? defaultTone : line.m_tone, options);
        }
        return;
    }
    for (const auto& raw : splitRawLines(fallbackText)) {
        appendStyled(out, raw, prefix, defaultTone, options);
    }
}

} // namespace

std::vector<CLFViewRenderedLine> CLFViewRenderer::render(
    const std::vector<CLFViewBlock>& blocks, const CLFViewRenderOptions& options) {
    std::vector<CLFViewRenderedLine> out;
    for (const auto& block : blocks) {
        switch (block.m_kind) {
            case CLFViewBlockKind::User: {
                const std::string prefix = options.m_asciiSymbols ? "> " : "❯ ";
                appendBodyLines(out, block.m_lines, block.m_copyText, prefix,
                                CLFViewTone::Normal, options);
                break;
            }
            case CLFViewBlockKind::Assistant: {
                // 助手正文是主体：即使默认compact也按终端宽度完整换行，不再单行
                // 截断丢尾部（运行实测截图修复）。Markdown只改显示副本，原文保留。
                CLFViewRenderOptions bodyOptions = options;
                bodyOptions.m_detailed = true;
                std::vector<CLFViewLine> rawLines = block.m_lines;
                if (rawLines.empty()) {
                    for (const auto& raw : splitRawLines(block.m_copyText))
                        rawLines.push_back(CLFViewLine{raw, CLFViewTone::Normal});
                }
                const auto display = simplifyAssistantMarkdown(rawLines);
                appendBodyLines(out, display, std::string(), "", CLFViewTone::Normal, bodyOptions);
                break;
            }
            case CLFViewBlockKind::CommandOutput: {
                // 命令/斜杠响应：保持文字原行（无角色前缀/无额外缩进）；SGR 已在
                // adapter 追加时剥为普通文本行，标题为空（不造命令成功符号）。
                for (const auto& line : block.m_lines) {
                    appendStyled(out, line.m_text, "", line.m_tone, options);
                }
                break;
            }
            default: {
                // 默认/紧凑主显示区的内容降噪：低信号成功簿记不占记录区；详细
                // transcript(Ctrl+O)/verbose 调试仍完整可审计。失败/取消/不确定
                // 由projector设false，首行/诊断永远可见。
                if (block.m_compactHidden && !options.m_detailed && !options.m_verbose) break;
                const CLFViewTone mainTone = toneForStatus(block.m_status);
                // 用户确认的三层工具卡：①主命令/动作行（明亮中性）②状态结果行
                // （成功绿✓/失败红✗/警告等）③下面浅色摘要预览（Muted）。旧块无
                // m_actionText仍只绘制m_title，兼容历史/直接构造测试。运行中只显示
                // 主命令行，终态才追加结果行，不在运行中重复两行。
                if (!block.m_actionText.empty()) {
                    std::string action = block.m_actionText;
                    if (options.m_asciiSymbols) action = asciiizeTitle(action);
                    appendStyled(out, action, "", CLFViewTone::Normal, options);
                }
                if (!block.m_title.empty()
                    && (block.m_actionText.empty() || block.m_status != CLFViewBlockStatus::Running)) {
                    std::string title = block.m_title;
                    if (options.m_asciiSymbols) title = asciiizeTitle(title);
                    appendStyled(out, title, "", mainTone, options);
                }
                // Ctrl+O/verbose 且详情 copyText 存在时，若块摘要行与详情正文某行
                // 完全相同（典型：execute_command 失败 compact 首几行 stderr 又出现
                // 在 stderr 分区），只保留详情里的那一份，避免重复；不同的告警/
                // 状态行仍照常显示。compact 路径不跳过任何行。
                std::vector<std::string> detailLinesForDedup;
                if ((options.m_detailed || options.m_verbose) && !block.m_copyText.empty()
                    && block.m_kind == CLFViewBlockKind::ToolInvocation) {
                    detailLinesForDedup = splitRawLines(block.m_copyText);
                }
                for (const auto& line : block.m_lines) {
                    bool duplicateInDetail = false;
                    for (const auto& detailLine : detailLinesForDedup) {
                        if (detailLine == line.m_text) { duplicateInDetail = true; break; }
                    }
                    if (!duplicateInDetail) {
                        appendStyled(out, line.m_text, "  ", line.m_tone, options);
                    }
                }
                // 摘要预算折叠提示：仅默认紧凑，详细/verbose已显示完整安全详情。
                if (!options.m_detailed && !options.m_verbose && block.m_summaryHiddenLines > 0
                    && block.m_kind == CLFViewBlockKind::ToolInvocation) {
                    appendStyled(out, "… +" + std::to_string(block.m_summaryHiddenLines)
                                 + " 行 · Ctrl+O 展开", "  ", CLFViewTone::Muted, options);
                }
                // 默认compact的小diff高信号例外：只绘制Projector认证的完整小diff
                // （全部+/-改动已含，≤24）。省略与标题重复的灰色计数摘要行；
                // hunk/上下文及+/-改动保留语义tone。大diff/截断仍仅标题摘要。
                if (!options.m_detailed && !options.m_verbose
                    && block.m_kind == CLFViewBlockKind::ToolInvocation
                    && (block.m_compactDetailVisible || block.m_compactDiffFolded)) {
                    if (block.m_compactDetailVisible) {
                        for (const auto& dl : block.m_detailLines) {
                            if (dl.m_tone == CLFViewTone::Muted) {
                                std::size_t p = dl.m_text.find_first_not_of(" \t");
                                if (p != std::string::npos && dl.m_text.compare(p, 4, "⎿ ") == 0
                                    && dl.m_text.find('+', p) != std::string::npos) {
                                    continue;   // 标题已有+N -N/耗时统计，默认不重复灰摘要
                                }
                            }
                            appendStyled(out, dl.m_text, "  ", dl.m_tone, options);
                        }
                    } else {
                        // 大 diff：首12改动行 + 折叠提示 + 末6改动行，保留原行号文本。
                        for (const auto& dl : compactFoldedDiff(block.m_detailLines)) {
                            appendStyled(out, dl.m_text, "  ", dl.m_tone, options);
                        }
                    }
                }
                // Ctrl+O/verbose安全输入（如execute_command完整命令）：默认compact不
                // 绘制，不给标题增加第二份；详细里以“输入:”标签展示，多行续行对齐。
                if ((options.m_detailed || options.m_verbose) && !block.m_inputText.empty()
                    && (block.m_kind == CLFViewBlockKind::ToolInvocation
                        || block.m_kind == CLFViewBlockKind::CommandOutput)) {
                    CLFViewRenderOptions inputOptions = options;
                    inputOptions.m_detailed = true;
                    const std::vector<std::string> inputLines = splitRawLines(block.m_inputText);
                    for (std::size_t i = 0; i < inputLines.size(); ++i) {
                        appendStyled(out, inputLines[i], i == 0 ? "  输入: " : "        ",
                                     CLFViewTone::Muted, inputOptions);
                    }
                }
                if ((options.m_detailed || options.m_verbose) && !block.m_copyText.empty()
                    && block.m_kind != CLFViewBlockKind::Assistant
                    && block.m_kind != CLFViewBlockKind::User) {
                    // 详细视图（Ctrl+O）与 ui.verbose 调试模式都内联已保留的干净
                    // copyText；verbose 不改变助手/用户行的紧凑投影，但工具明细
                    // 仍按可用宽度硬换行完整显示（不截断丢内容）。同一块只展开一次。
                    CLFViewRenderOptions copyOptions = options;
                    copyOptions.m_detailed = true;
                    if (!block.m_detailLines.empty()) {
                        // 结构化着色详情（目前为写操作 diff或todo人话清单）：按后端
                        // 原有行号预览文本与tone显示；用户明确要求保留行号、不走无号样式。
                        for (const auto& dl : block.m_detailLines) {
                            appendStyled(out, dl.m_text, "  ", dl.m_tone, copyOptions);
                        }
                    } else {
                        for (const auto& raw : splitRawLines(block.m_copyText)) {
                            appendStyled(out, raw, "  ", CLFViewTone::Muted, copyOptions);
                        }
                    }
                }
                if ((options.m_detailed || options.m_verbose) && block.m_detailTruncated) {
                    CLFViewRenderOptions markOptions = options;
                    markOptions.m_detailed = true;
                    appendStyled(out, "… 详情已截断（后端/显示上限）", "  ",
                                 CLFViewTone::Muted, markOptions);
                }
                break;
            }
        }
    }
    return out;
}

std::vector<CLFViewRenderedLine> CLFViewRenderer::render(
    const CLFViewStore& store, const CLFViewRenderOptions& options) {
    auto lines = render(store.blocks(), options);
    // 瞬态状态槽：不属于任何块/不改内容 revision，只在渲染末尾作为一行提示
    //（由上层状态区/渲染器合并；Store 内容仍在成功/终态时清空）。
    if (!store.transientStatus().empty()) {
        appendStyled(lines, store.transientStatus(), "  ", store.transientTone(), options);
    }
    return lines;
}

} // namespace CLF::CLFTUI
