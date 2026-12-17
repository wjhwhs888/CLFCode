// CLFReplView.cpp — REPL 渲染器实现（批次 A1 纯搬移：原 CLFRepl::run() 内
// Renderer 闭包 178-484 + hitTest lambda 486-513 + CPR/ANSI 剥离两处同构收敛）
// ⚠ 纯搬移批次纪律：逐行搬移不改行为；成员状态仍驻留 CLFRepl（friend 访问）

#include "CLFTUI/CLFReplView.hpp"

#include "CLFTUI/CLFRepl.hpp"
#include "CLFTUI/CLFViewTerminalAdapter.hpp"
#include "CLFTUI/CLFViewRenderer.hpp"
#include "CLFTUI/CLFAnsiParser.hpp"
#include "CLFTUI/CLFAsyncSubmit.hpp"
#include "CLFTUI/CLFCommandDispatcher.hpp"
#include "CLFTUI/CLFConfirmBar.hpp"
#include "CLFTUI/CLFSelectionModel.hpp"
#include "CLFTUI/CLFTerminal.hpp"
#include "CLFTUI/CLFTipsBar.hpp"
#include "CLFView/CLFActivityPanel.hpp"
#include "CLFView/CLFActivityText.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFTypes/CLFTextUtil.hpp"   // A2：utf8SafeHead
#include "CLFTypes/CLFPlatform.hpp"   // 平台层收敛（2026-09-23）：consoleCursorPosition 原语

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
// NOMINMAX：禁 windows.h 的 min/max 宏（本文件使用 std::min——C2589 实抓，
// 宏展开破坏 std::min 调用；全文件无裸 min/max 宏依赖，零影响）
// 条件定义：CLion 自带 MinGW 的 os_defines.h 已预定义（值 1）——重复定义
// 触发 GCC -Werror
#ifndef NOMINMAX
#define NOMINMAX
#endif
// 拖选坐标自校准（GetConsoleScreenBufferInfo：CLion 的 ConPTY 不响应 CPR）
#include <windows.h>
#endif

namespace CLF::CLFTUI {
using CLF::CLFCore::CLFTextUtil;   // A2
using namespace CLF::CLFCore;

// CPR/ANSI 残留剥离（A1 抽取：两处逐字同构）
std::string& stripCprResidual(std::string& inputText) {
    // 终端 CPR \033[n;mR 的 \033 被 CatchEvent 吃掉后，[n;mR 作为
    // Character 事件到达。统一剥离。
    for (size_t i = 0; i < inputText.size(); ) {
        if (inputText[i] == '\033') {
            size_t end = i + 1;
            while (end < inputText.size() && inputText[end] >= 0x20
                   && inputText[end] < 0x40) ++end;
            if (end < inputText.size() && inputText[end] >= 0x40
                && inputText[end] <= 0x7E) ++end;
            inputText.erase(i, end - i);
        } else { ++i; }
    }
    if (inputText.size() >= 3 && inputText.back() == 'R') {
        auto pos = inputText.rfind('[');
        if (pos != std::string::npos && pos + 2 < inputText.size()) {
            bool valid = true;
            for (size_t j = pos + 1; j + 1 < inputText.size(); ++j) {
                char c = inputText[j];
                if (!((c >= '0' && c <= '9') || c == ';')) { valid = false; break; }
            }
            if (valid) inputText.erase(pos);
        }
    }
    return inputText;
}

// SGR 分段 → ftxui 元素（CLFAnsiParser 输出的 fg 码映射为装饰器）。
// FTXUI text() 的 Utf8ToGlyphs 会丢弃控制字符（ESC），内嵌转义无法直达终端——
// 渲染层解析转义 + 装饰器着色与状态点/modeLine 同机制（2026-09-08 修复 v2）
// v3.1：分段由 addRow 统一产出（segs 平行存储），本函数只做映射
ftxui::Element buildStyledLine(const std::string& plain,
                               const std::vector<CLFAnsiSegment>& segs) {
    if (segs.empty()) return ftxui::text(plain);   // 无样式直通（内容流大路径）
    ftxui::Elements els;
    els.reserve(segs.size());
    for (const auto& s : segs) {
        auto el = ftxui::text(s.text);
        switch (s.fg) {
        case 31: el = el | ftxui::color(ftxui::Color::Red); break;
        case 32: el = el | ftxui::color(ftxui::Color::Green); break;      // rich tone Success/Added
        case 33: el = el | ftxui::color(ftxui::Color::Yellow); break;     // rich tone Warning
        case 36: el = el | ftxui::color(ftxui::Color::Cyan); break;
        case 90: el = el | ftxui::color(ftxui::Color::GrayDark); break;
        case 96: el = el | ftxui::color(ftxui::Color::CyanLight); break;
        default: break;
        }
        if (s.bold) el = el | ftxui::bold;
        els.push_back(std::move(el));
    }
    return ftxui::hbox(std::move(els));
}

CLFReplView::CLFReplView(CLFRepl& repl, CLFTerminal* terminal, std::string& inputText,
                         ftxui::Component input, CLFConfirmBar& confirmBar,
                         CLFAsyncSubmit& asyncSubmit,
                         std::function<void(const std::string&)> dbgEvt,
                         std::function<std::string(const std::string&)> escDbg)
    : m_repl(repl)
    , m_terminal(terminal)
    , m_inputText(inputText)
    , m_input(std::move(input))
    , m_confirmBar(confirmBar)
    , m_asyncSubmit(asyncSubmit)
    , m_dbgEvt(std::move(dbgEvt))
    , m_escDbg(std::move(escDbg)) {
}

ftxui::Element CLFReplView::render() {
    // ---- 原闭包捕获 → 局部别名（保持搬移体逐行可对照）----
    auto* terminal = m_terminal;
    auto& inputText = m_inputText;
    auto& scrollView = m_scrollView;
    auto& dbgEvt = m_dbgEvt;
    auto& escDbg = m_escDbg;
    auto& m_lastSnapshot = m_repl.m_lastSnapshot;
    auto& m_selection = m_repl.m_selection;
    auto& m_lastRowMap = m_repl.m_lastRowMap;
    auto& m_lastRowTexts = m_repl.m_lastRowTexts;
    auto& m_lastRowStyles = m_repl.m_lastRowStyles;
    auto& m_lastRowSegments = m_repl.m_lastRowSegments;
    auto& m_showThinking = m_repl.m_showThinking;
    auto& m_foldJustToggled = m_repl.m_foldJustToggled;
    auto& m_needRestoreInput = m_repl.m_needRestoreInput;
    auto& m_lastSubmittedInput = m_repl.m_lastSubmittedInput;
    auto& m_agent = m_repl.m_agent;
    auto& m_dispatcher = m_repl.m_dispatcher;

    if (terminal) terminal->consumeRefreshPending();

    // 每帧剥离 CPR / ANSI 残留（\033 被 CatchEvent 吃掉后残留 [n;mR）
    // 不能用 m_justInterrupted 单帧判断（CPR 字节可能在渲染后到达）
    stripCprResidual(inputText);
    // 中断后恢复上次提交的输入
    if (m_needRestoreInput) {
        if (inputText.empty()) {
            inputText = m_lastSubmittedInput;
        }
        m_needRestoreInput = false;
    }

    m_lastSnapshot = terminal ? terminal->contentSnapshot()
                              : CLFTerminal::ContentSnapshot{};
    const auto& snap = m_lastSnapshot;

    // confirm 激活即清选区（confirm 分支以外的事件通道外兜底）
    if (terminal && terminal->isConfirmActive())
        m_selection.clear();

    // 获取终端宽度用于硬换行（避免长行超出视口）
    int termW = CLFTerminal::getTerminalWidth();
    int wrapW = (termW > 20) ? termW : 78;

    // 显示宽度工具统一走 CLFSelectionModel（渲染硬换行 / 选区换算 / 高亮拆分共用）

    // ---- 行映射表 + 行文本 + 行样式（选区坐标与提取的依据，每帧重建） ----
    // 行样式码：0=无 1=绿(Add) 2=红(Remove) 3=dim
    m_lastRowMap.clear();
    m_lastRowTexts.clear();
    m_lastRowStyles.clear();
    m_lastRowSegments.clear();
    auto addRow = [&](std::string text, RowKind kind, size_t lineIdx,
                      size_t partIdx, int style) {
        // ANSI 修复 v3.1：行文本在入口统一剥转义（选区坐标/渲染/复制收敛至
        // clean 空间——含转义字节曾致拖选起始错位）；样式分段平行存储供渲染
        std::vector<CLFAnsiSegment> segs;
        if (text.find('\033') != std::string::npos) {
            segs = CLFAnsiParser::parse(text);
            std::string clean;
            clean.reserve(text.size());
            for (const auto& s : segs) clean += s.text;
            text = std::move(clean);
        }
        m_lastRowMap.push_back(RowInfo{kind, lineIdx, partIdx});
        m_lastRowTexts.push_back(std::move(text));
        m_lastRowStyles.push_back(style);
        m_lastRowSegments.push_back(std::move(segs));
    };

    const bool hasStyles = (snap.lineStyles.size() == snap.lines.size());

    for (size_t i = 0; i < snap.lines.size(); ++i) {
        const auto& l = snap.lines[i];
        int style = 0;
        if (hasStyles && i < snap.lineStyles.size()) {
            auto s = static_cast<CLF::CLFTypes::ICLFOutput::LineStyle>(
                snap.lineStyles[i]);
            style = (s == CLF::CLFTypes::ICLFOutput::LineStyle::Add) ? 1
                  : (s == CLF::CLFTypes::ICLFOutput::LineStyle::Remove) ? 2
                  : (s == CLF::CLFTypes::ICLFOutput::LineStyle::Context) ? 3 : 0;
        }
        int lineW = CLFTextUtil::renderDisplayWidth(l);
        if (wrapW > 0 && lineW > wrapW) {
            // CJK 感知硬换行（2026-09-22 渲染口径——与 FTXUI 布局同表）：
            // 每个 part 是独立的渲染行（选区行映射的基本单元）。原 charWidth
            // 口径对 ⎿/●/❯/块字等非宽多字节符号多算 1 宽致折行点提前，
            // 渲染口径与选区 colToByte 自此统一（启动横幅批次 F0 修复）
            size_t partIdx = 0;
            for (const auto& part : CLFTextUtil::wrapLines(l, wrapW)) {
                addRow(part, RowKind::Content, i, partIdx++, style);
            }
        } else {
            addRow(l, RowKind::Content, i, 0, style);
        }
    }
    if (!snap.pendingLine.empty()) {
        const auto& pl = snap.pendingLine;
        if (wrapW > 0) {
            // CJK 感知宽度切分（与主内容硬换行统一——渲染口径，2026-09-22）
            size_t partIdx = 0;
            for (const auto& part : CLFTextUtil::wrapLines(pl, wrapW)) {
                addRow(part, RowKind::Pending, 0, partIdx++, 0);
            }
        } else {
            addRow(pl, RowKind::Pending, 0, 0, 0);
        }
    }

    // ---- 思考过程（内容区最后；rich默认降噪，Ctrl+T显式/Ctrl+O详细/verbose展开）----
    // §13 B8：thinking仅Ctrl+O/verbose展开（遵守现有思考内容开关/脱敏）；
    // legacy非rich保持原行为。仅门控绘制，不改snapshot、模型推理或落库。
    if (snap.thinkingActive || !snap.thinkingLines.empty()) {
        const bool richView = m_repl.m_viewAdapter != nullptr;
        const bool auditView = richView && (m_repl.m_viewAdapter->isDetailed()
                                             || m_repl.m_viewAdapter->isVerbose());
        if (shouldRenderThinkingRows(richView, m_showThinking, auditView)) {
            // P1-3: 折叠行摘要——running 取实时尾行，完成取首行
            // （A2：UTF-8 边界截断 lambda → CLFTextUtil::utf8SafeHead）
            std::string fold = "  Thought for " + CLF::CLFCore::formatDurationSeconds(snap.thinkingElapsed);
            if (!snap.thinkingLines.empty()) {
                const std::string& src = snap.thinkingActive
                    ? snap.thinkingLines.back() : snap.thinkingLines.front();
                fold += " · " + CLFTextUtil::utf8SafeHead(src, 80);
            }
            fold += " (ctrl+t 展开)";
            addRow(fold, RowKind::ThinkingFold, 0, 0, 3);
            if (!snap.thinkingActive
                && shouldExpandThinkingLines(m_showThinking, auditView)
                && !snap.thinkingLines.empty()) {
                for (size_t i = 0; i < snap.thinkingLines.size(); ++i)
                    addRow("  " + snap.thinkingLines[i], RowKind::ThinkingLine, i, 0, 3);
            }
        }
    }

    // ---- P2-1: 恢复回显折叠块（滚动区末尾） ----
    size_t foldLineIdx = 0;
    if (!snap.foldedSummary.empty()) {
        foldLineIdx = m_lastRowMap.size();
        std::string marker = snap.foldedExpanded ? "▾" : "▸";
        addRow("  " + marker + " " + snap.foldedSummary,
               RowKind::FoldSummary, 0, 0, 3);
        if (snap.foldedExpanded) {
            for (size_t i = 0; i < snap.foldedLines.size(); ++i) {
                // 与主内容一致的 CJK 感知硬换行（渲染口径，2026-09-22）
                const std::string remaining = "  " + snap.foldedLines[i];
                int lw = CLFTextUtil::renderDisplayWidth(remaining);
                if (wrapW > 0 && lw > wrapW) {
                    size_t partIdx = 0;
                    for (const auto& part : CLFTextUtil::wrapLines(remaining, wrapW)) {
                        addRow(part, RowKind::FoldLine, i, partIdx++, 3);
                    }
                } else {
                    addRow(remaining, RowKind::FoldLine, i, 0, 3);
                }
            }
        }
    }

    // ---- 元素构建（含选区高亮：切片前按全局行号应用，切片保留元素） ----
    ftxui::Elements allLines;
    allLines.reserve(m_lastRowTexts.size());
    auto decorate = [](int style, ftxui::Element el) -> ftxui::Element {
        if (style == 1) return el | ftxui::color(ftxui::Color::Green);
        if (style == 2) return el | ftxui::color(ftxui::Color::Red);
        if (style == 3) return ftxui::dim(el);
        return el;
    };
    for (size_t i = 0; i < m_lastRowTexts.size(); ++i) {
        const std::string& rowText = m_lastRowTexts[i];   // clean 文本（addRow 已剥转义）
        auto sel = m_selection.rowSelection(static_cast<int>(i), rowText.size());
        if (!sel) {
            // 渲染层样式分段（SGR 转义 → ftxui 装饰器，修复 v2/v3.1）
            allLines.push_back(decorate(m_lastRowStyles[i],
                                        buildStyledLine(rowText, m_lastRowSegments[i])));
            continue;
        }
        // 三段拆分：选中段加 bgcolor，行级样式（diff 色/dim）整行保留。
        // rowText 已是 clean——sel 字节偏移与文本空间一致（拖选临时态无颜色）
        size_t a = sel->first, b = sel->second;
        ftxui::Elements segs;
        if (a > 0) segs.push_back(ftxui::text(rowText.substr(0, a)));
        segs.push_back(ftxui::text(rowText.substr(a, b - a))
                       | ftxui::bgcolor(ftxui::Color::Grey30));
        if (b < rowText.size()) segs.push_back(ftxui::text(rowText.substr(b)));
        allLines.push_back(decorate(m_lastRowStyles[i], ftxui::hbox(std::move(segs))));
    }

    scrollView.update(static_cast<int>(allLines.size()),
                      CLFTerminal::getTerminalHeight(), 7);
    // R5: 折叠/展开切换后保持折叠行可见（防顶出视口）
    if (m_foldJustToggled) {
        m_foldJustToggled = false;
        if (!snap.foldedSummary.empty())
            scrollView.keepLineVisible(static_cast<int>(foldLineIdx));
    }
    auto contentArea = ftxui::vbox(scrollView.renderWindow(allLines)) | ftxui::flex;

    // ---- 渐进式进度块（插在内容区和 statusLine 之间） ----
    // D4: 动画帧按时间差推进（事件驱动，无定时器线程——流静止则动画静止）
    // P1-1: 帧计算上提，进度块与 running 状态点共用
    static const char* kSpinFrames[] = {"⠋","⠙","⠹","⠸","⠼","⠴","⠦","⠧","⠇","⠏"};
    auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    size_t frame = static_cast<size_t>(nowMs / 100) % 10;
    ftxui::Elements progressElements;
    if (!snap.progressLines.empty()) {
        for (size_t pi = 0; pi < snap.progressLines.size(); ++pi) {
            const auto& pl = snap.progressLines[pi];
            if (pl.empty()) continue;
            std::string line = pl;
            // 仅末行附加动画帧（P0-4 单行进度的执行中态）
            if (pi == snap.progressLines.size() - 1)
                line += " " + std::string(kSpinFrames[frame]);
            progressElements.push_back(ftxui::text(line));
        }
    }

    // P1-1: 状态点 + 文本（渲染条件：文本非空 || kind != None，F5）
    ftxui::Element statusLine = ftxui::emptyElement();
    if (!snap.statusText.empty()
        || snap.statusKind != CLF::CLFTypes::ICLFOutput::StatusKind::None) {
        ftxui::Elements statusParts;
        switch (snap.statusKind) {
        case CLF::CLFTypes::ICLFOutput::StatusKind::Running:
            statusParts.push_back(ftxui::text("  " + std::string(kSpinFrames[frame]))
                                  | ftxui::color(ftxui::Color::CyanLight));
            break;
        case CLF::CLFTypes::ICLFOutput::StatusKind::Done:
            statusParts.push_back(ftxui::text("  ●")
                                  | ftxui::color(ftxui::Color::GreenLight));
            break;
        case CLF::CLFTypes::ICLFOutput::StatusKind::Warn:
            statusParts.push_back(ftxui::text("  ●")
                                  | ftxui::color(ftxui::Color::Orange1));
            break;
        case CLF::CLFTypes::ICLFOutput::StatusKind::Error:
            statusParts.push_back(ftxui::text("  ✕")
                                  | ftxui::color(ftxui::Color::RedLight));
            break;
        default:
            break;
        }
        if (!snap.statusText.empty())
            statusParts.push_back(ftxui::dim(ftxui::text(snap.statusText)));
        statusLine = ftxui::hbox(std::move(statusParts));
    }

    // 状态栏：模型名 │ 目录 │ 安全模式 │ 快捷键
    // 模式 → 颜色映射
    auto modeColor = [&]() -> ftxui::Color {
        std::string mode = m_dispatcher->modeName();
        if (mode == "auto")    return ftxui::Color::GreenLight;
        if (mode == "analyze") return ftxui::Color::Magenta;  // D1: 蓝让给 running
        if (mode == "edit")    return ftxui::Color::Orange1;
        if (mode == "manual")  return ftxui::Color::GrayDark;
        return ftxui::Color::GrayDark;
    };
    auto sep = [] {
        return ftxui::separatorCharacter("│")
             | ftxui::color(ftxui::Color::GrayDark);
    };
    // 会话缓存命中率（底部常亮参数行——与模型名/安全模式同列；渲染线程读，
    // 回合线程累计，撕裂至多显示旧值一帧，与 m_totalTokensUsed 同模式）
    // 无 usage 数据/零命中 → emptyElement 零占用（不宣称 0%）
    const std::string cacheHitText = m_agent.getSessionUsage().percentText();
    ftxui::Element cacheHitEl = ftxui::emptyElement();
    if (!cacheHitText.empty()) {
        cacheHitEl = ftxui::hbox({
            sep(),
            ftxui::text(" ⚡缓存命中 " + cacheHitText + "%") | ftxui::dim,
        });
    }
    auto modeLine = ftxui::hbox({
        ftxui::text("  ")
          | ftxui::color(ftxui::Color::RedLight),  // 缩进不算
        ftxui::text(m_agent.getConfig().m_modelName)
          | ftxui::color(ftxui::Color::RedLight)
          | ftxui::bold,
        sep(),
        // u8path 构造：getWorkingDir 返回 UTF-8，窄字符 path 构造会按
        // ANSI 代码页（CP936）转宽字符 → 中文目录名乱码（v0.4.2 修复）
        ftxui::text(" 📁 " + std::filesystem::u8path(
            CLFConfigLoader::getWorkingDir()).filename().u8string())
          | ftxui::color(ftxui::Color::GreenLight),
        cacheHitEl,
        sep(),
        ftxui::text(" 🔒 " + m_dispatcher->modeName())
          | ftxui::color(modeColor()),
        ftxui::text("  Shift+Tab 切换  ")
          | ftxui::dim,
        ftxui::filler(),
        ftxui::text("/help 帮助  ")
          | ftxui::dim,
    });

    auto thinSep = [] {
        return ftxui::separatorLight()
             | ftxui::color(ftxui::Color::CyanLight);
    };

    if (dbgEvt)
        dbgEvt("Render input=" + std::to_string(inputText.size())
               + " rows=" + std::to_string(m_lastRowTexts.size()));

    // T4: 任务面板（contentArea 与 progressElements 之间，§3.1）。
    // getTodos 锁内副本 + isTodoPanelDone 原子——渲染线程安全（§3.9）；
    // 空清单/已收尾 → 空 Element 零占用
    ftxui::Elements todoPanelElements;
    for (const auto& l : buildTodoPanelLines(
             m_agent.getTodos(), m_agent.isTodoPanelDone())) {
        todoPanelElements.push_back(
            ftxui::text(l.text) | ftxui::color(l.color));
    }
    auto todoPanel = ftxui::vbox(std::move(todoPanelElements));

    // V2a：ActivityBar（仅 rich + 配置 activity_bar；仅 active 非空时占一行）。
    ftxui::Element activityBar = ftxui::emptyElement();
    ftxui::Element activityPanel = ftxui::emptyElement();
    if (m_repl.m_viewAdapter) {
        const auto activeItems = m_repl.m_activityHub.currentItems();
        const std::string summary = CLF::CLFView::formatActivitySummary(activeItems);
        if (m_repl.m_activityBarEnabled && !summary.empty()) {
            activityBar = ftxui::text("  ⚡ " + summary + "  F2 查看")
                        | ftxui::color(ftxui::Color::CyanLight);
        }
        if (m_repl.m_activityPanelOpen) {
            ftxui::Elements rows;
            rows.push_back(ftxui::text("  ● 活动任务（F2 关闭）") | ftxui::bold);
            if (activeItems.empty()) {
                rows.push_back(ftxui::text(std::string("  ") + CLF::CLFView::kActivityEmptyText)
                              | ftxui::dim);
            } else {
                const auto panel = CLF::CLFView::buildActivityPanel(
                    activeItems, static_cast<long long>(nowMs));
                for (const auto& line : panel.m_lines) {
                    rows.push_back(ftxui::text("  " + line) | ftxui::dim);
                }
            }
            activityPanel = ftxui::vbox(std::move(rows));
        }
    }

    return ftxui::vbox({
        contentArea,
        todoPanel,
        activityBar,
        activityPanel,
        ftxui::vbox(std::move(progressElements)),
        statusLine,
        // A5：Tips 行——仅请求处理中显示（busy），空闲自动空 Element；
        // 原子读 busy/ticker 状态，渲染线程安全（设计 §3.4）
        m_repl.m_tipsBar ? m_repl.m_tipsBar->render(m_asyncSubmit.busy())
                         : ftxui::emptyElement(),
        // 命令候选面板（2026-09-21）：输入框上方、分隔线之上——命令模式
        // 时列出注册表匹配命令，其余时刻空 Element 零占用
        buildCommandHintPanel(inputText),
        thinSep(),
        m_input->Render(),
        thinSep(),
        modeLine,
        // C4：确认栏渲染走快照（状态收 private 后不再直读 Terminal 成员）
        m_confirmBar.render(m_lastSnapshot),
    });
}

ftxui::Element CLFReplView::buildCommandHintPanel(const std::string& inputText) {
    // 命令模式判定：非空 + 首字符 '/' + 不含空格（含空格 = 已进入参数
    // 阶段，面板收起——用户定案 2026-09-21）
    if (inputText.empty() || inputText[0] != '/' ||
        inputText.find(' ') != std::string::npos) {
        return ftxui::emptyElement();
    }

    const auto matches = m_repl.m_dispatcher->matchingCommands(inputText);
    if (matches.empty()) return ftxui::emptyElement();  // 无匹配不显示面板

    constexpr int kMaxHintRows = 6;  // 折叠上限（13 命令防顶飞内容区）
    const size_t shown = std::min(matches.size(), static_cast<size_t>(kMaxHintRows));
    ftxui::Elements lines;
    for (size_t i = 0; i < shown; ++i) {
        lines.push_back(
            ftxui::hbox({
                ftxui::text("  " + matches[i]->m_name) | ftxui::bold,
                ftxui::text("  " + matches[i]->m_description) | ftxui::dim,
            }));
    }
    if (matches.size() > shown) {
        lines.push_back(
            ftxui::text("  … 还有 " + std::to_string(matches.size() - shown)
                        + " 个") | ftxui::dim);
    }
    return ftxui::vbox(std::move(lines)) | ftxui::dim;
}

std::optional<std::tuple<int, int, int>> CLFReplView::hitTest(int x, int y) {
    // 原 hitTest lambda 486-513 搬移
    auto& m_lastRowMap = m_repl.m_lastRowMap;
    auto& m_lastRowTexts = m_repl.m_lastRowTexts;
    auto& scrollView = m_scrollView;
    auto& dbgEvt = m_dbgEvt;
    auto& escDbg = m_escDbg;

    calibratePoint(x, y);   // 自校准 + JediTerm 补偿（详见 calibratePoint）

    if (m_lastRowMap.empty()) return std::nullopt;
    auto [vs, ve] = scrollView.visibleRange();
    if (ve <= vs) return std::nullopt;
    int gRow = vs + y - scrollView.topHintCount();
    if (gRow < vs) gRow = vs;  // 顶提示行 → 首行
    if (gRow >= ve || gRow >= static_cast<int>(m_lastRowTexts.size()))
        return std::nullopt;   // 内容区以下 → 放行
    const std::string& rowText = m_lastRowTexts[gRow];
    size_t bStart = CLFSelectionModel::colToByte(rowText, x);
    size_t bEnd   = CLFSelectionModel::colToByteEnd(rowText, x);
    if (dbgEvt)
        dbgEvt("  hit vs=" + std::to_string(vs) + " ve=" + std::to_string(ve)
               + " hints=" + std::to_string(scrollView.topHintCount())
               + " -> row=" + std::to_string(gRow)
               + " b0=" + std::to_string(bStart)
               + " b1=" + std::to_string(bEnd)
               + " text='" + escDbg(rowText) + "'");
    return std::make_tuple(gRow, static_cast<int>(bStart),
                           static_cast<int>(bEnd));
}

void CLFReplView::calibratePoint(int& x, int& y) const {
#ifdef _WIN32
    // 拖选坐标自校准（2026-09-09）：CLion(JediTerm) 的 ConPTY 不响应 CPR
    // 查询（取证实证：查询发出、零响应），FTXUI 鼠标偏移恒为初始值 (1,1)，
    // frame 原点非屏幕原点时拖选错位。
    // 自校准：控制台光标 − 渲染定稿光标 frame 内坐标（LastFrameCursor，
    // 帧尾 CUP 目标）= frame 原点。组件层坐标已减过 cursor 偏移
    // （x = raw − CursorOffsetX），加回同一偏移再减原点——两项抵消，结果
    // 恒为 raw − origin，与 CPR 校准与否无关（CPR 有无响应公式幂等）。
    // 基准统一（2026-09-20 根因修复）：origin 与 raw 同取 1 基——平台层
    // consoleCursorPosition 返回 1 基光标（0 基 +1 已吸收），LastFrameCursor
    // 为 0 基 frame 内坐标，相减即 frame 原点的 1 基屏幕坐标；SGR 鼠标 raw
    // 亦 1 基。此前 origin 按 0 基参与 raw(1 基) − origin，拖选恒偏
    // +1 行/+1 列（原生 PowerShell/WT 取证实证）。
    // CLion(JediTerm) 已知局限（2026-09-09 用户定案"接受局限"）：其 SGR
    // 鼠标 y 含内部行号计数偏移（实测 4~6+，每次启动增长——\033[3J 清屏
    // 不清计数、CPR 无响应、ConPTY 缓冲=视口，程序侧不可测）。默认补偿 4
    // （2026-09-20 基准统一 origin 转 1 基后由 5 调至 4——origin +1 已
    // 相当于多减 1 行，补偿减 1 保持 CLion 拖选净效果与 v0.7.4 实测一致）；
    // CLF_MOUSE_OFFSET_Y 环境变量可精确覆盖微调。外部终端无此偏移——
    // 仅 TERMINAL_EMULATOR=JetBrains-JediTerm 时补偿。
    static const bool kIsJediTerm = [] {
        const char* emu = std::getenv("TERMINAL_EMULATOR");
        return emu && std::string(emu).find("JediTerm") != std::string::npos;
    }();
    static const int kScrollbackRows = [] {
        const char* off = std::getenv("CLF_MOUSE_OFFSET_Y");
        if (off && *off) {
            try { return std::stoi(off); } catch (...) {}
        }
        return 4;
    }();
    if (m_terminal) {
        if (auto* scr = m_terminal->screen()) {
            // 取数下沉平台层（2026-09-23：只搬取数不搬算式——1 基光标原语，
            // 算式与补偿原样保留）
            int cursorX = 0, cursorY = 0;
            if (CLF::CLFCore::CLFPlatform::consoleCursorPosition(cursorX, cursorY)) {
                const int originX = cursorX - scr->LastFrameCursorX();
                int originY = cursorY - scr->LastFrameCursorY();
                if (kIsJediTerm)
                    originY += kScrollbackRows;
                x += scr->CursorOffsetX() - originX;
                y += scr->CursorOffsetY() - originY;
            }
        }
    }
#else
    // [未验证] 非 Windows 无 csbi 概念——校准 no-op（清单 #2 补显式分支；
    // aboveContent/belowContent 的校准基准第二期按终端协议补）
    (void)x;
    (void)y;
#endif
}

bool CLFReplView::aboveContent(int y) const {
    int x = 0;   // 校准对 x/y 相互独立，x 仅作占位
    calibratePoint(x, y);
    return y <= 0;
}

bool CLFReplView::belowContent(int y) const {
    int x = 0;
    calibratePoint(x, y);
    return y >= m_scrollView.contentHeight();
}

} // namespace CLF::CLFTUI
