// CLFViewTerminalAdapter.cpp — rich 视图接线适配器实现（V1-C 第一阶段）

#include "CLFTUI/CLFViewTerminalAdapter.hpp"

#include <utility>
#include <vector>

#include "CLFTUI/CLFAnsi.hpp"
#include "CLFTUI/CLFAnsiParser.hpp"
#include "CLFTUI/CLFTerminal.hpp"
#include "CLFView/CLFViewText.hpp"
#include "CLFView/CLFSubagentNoticeView.hpp"

namespace CLF::CLFTUI {

using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventBus;
using CLF::CLFTypes::ChannelPolicy;
using CLF::CLFTypes::CLFSubscription;
using CLF::CLFView::CLFViewTone;

namespace {

// 语义 tone → 受控 SGR。只在 colorEnabled && VT enabled 时包裹；无色时原样。
std::string colorize(const std::string& text, CLFViewTone tone, bool colorEnabled) {
    if (!colorEnabled || !CLFAnsi::isEnabled() || text.empty()) return text;
    const char* code = nullptr;
    switch (tone) {
        case CLFViewTone::Success:
        case CLFViewTone::Added:    code = "32"; break;   // green
        case CLFViewTone::Warning:  code = "33"; break;   // yellow
        case CLFViewTone::Error:
        case CLFViewTone::Removed:  code = "31"; break;   // red
        case CLFViewTone::Muted:
        case CLFViewTone::Context:  code = "90"; break;   // bright black
        case CLFViewTone::Normal:   code = nullptr; break;
    }
    if (!code) return text;
    return std::string("\033[") + code + "m" + text + "\033[0m";
}

int currentTerminalWidth() {
    const int w = CLFTerminal::getTerminalWidth();
    return w > 0 ? w : 80;
}

} // namespace

CLFViewTerminalAdapter::CLFViewTerminalAdapter(CLFEventBus* bus, CLFTerminal* terminal,
                                               bool colorEnabled, bool verbose)
    : m_bus(bus), m_terminal(terminal), m_colorEnabled(colorEnabled), m_verbose(verbose) {
    if (m_terminal) m_terminal->setRichViewEnabled(true);
    if (!m_bus) return;
    m_semanticSub = m_bus->subscribe(
        [this](const CLFAgentEvent& ev) { onEvent(ev); }, ChannelPolicy::Lossless);
    m_deltaSub = m_bus->subscribe(
        [this](const CLFAgentEvent& ev) { onEvent(ev); }, ChannelPolicy::Coalescing);
}

CLFViewTerminalAdapter::~CLFViewTerminalAdapter() {
    if (m_semanticSub.m_bus) m_semanticSub.unsubscribe();
    if (m_deltaSub.m_bus) m_deltaSub.unsubscribe();
    if (m_terminal) m_terminal->setRichViewEnabled(false);
}

void CLFViewTerminalAdapter::onEvent(const CLFAgentEvent& ev) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (!m_terminal) return;
    const auto viewEvents = m_projector.project(ev);
    if (viewEvents.empty()) return;
    for (const auto& ve : viewEvents) {
        (void)m_store.apply(ve);
    }
    rerenderLocked();
}

void CLFViewTerminalAdapter::rerenderLocked() {
    CLFViewRenderOptions options;
    options.m_width = currentTerminalWidth();
    options.m_detailed = m_detailed;        // Ctrl+O 全局详细投影（同 store 重渲染）
    options.m_verbose = m_verbose;          // ui.verbose：工具明细实时内联（启动期 bool）
    options.m_asciiSymbols = !m_colorEnabled;

    const auto rendered = CLFViewRenderer::render(m_store, options);
    std::vector<std::string> lines;
    lines.reserve(rendered.size());
    for (const auto& line : rendered) {
        lines.push_back(colorize(line.m_text, line.m_tone, m_colorEnabled));
    }
    m_terminal->setViewTranscript(std::move(lines));
}

void CLFViewTerminalAdapter::reset() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_projector.reset();
    m_store.reset();
    if (m_terminal) m_terminal->clearViewTranscript();
}

bool CLFViewTerminalAdapter::toggleDetailed() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_detailed = !m_detailed;
    if (m_terminal) rerenderLocked();
    return m_detailed;
}

void CLFViewTerminalAdapter::setDetailed(bool detailed) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_detailed == detailed) return;
    m_detailed = detailed;
    if (m_terminal) rerenderLocked();
}

bool CLFViewTerminalAdapter::isDetailed() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_detailed;
}

void CLFViewTerminalAdapter::appendCommandOutput(const std::string& text) {
    if (text.empty()) return;
    // 按 LF 切段（保留中间空行；不产生尾幽灵行）；去 SGR/控制后作为普通数据行。
    std::vector<CLF::CLFView::CLFViewLine> lines;
    std::string cur;
    for (char c : text) {
        if (c == '\r') continue;
        if (c == '\n') {
            lines.push_back(CLF::CLFView::CLFViewLine{
                CLF::CLFView::CLFViewText::sanitizeUntrusted(CLFAnsiParser::strip(cur)),
                CLF::CLFView::CLFViewTone::Normal});
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) {
        lines.push_back(CLF::CLFView::CLFViewLine{
            CLF::CLFView::CLFViewText::sanitizeUntrusted(CLFAnsiParser::strip(cur)),
            CLF::CLFView::CLFViewTone::Normal});
    }
    if (lines.empty()) return;

    std::lock_guard<std::mutex> lk(m_mutex);
    CLF::CLFView::CLFViewBlock b;
    b.m_blockId = "command:" + std::to_string(++m_commandSeq);
    b.m_kind = CLF::CLFView::CLFViewBlockKind::CommandOutput;
    b.m_status = CLF::CLFView::CLFViewBlockStatus::Ok;
    b.m_lines = std::move(lines);
    b.m_trusted = true;
    b.m_sanitizeAsData = false;
    CLF::CLFView::CLFViewEvent ev;
    ev.m_kind = CLF::CLFView::CLFViewEventKind::BlockClosed;
    ev.m_block = std::move(b);
    (void)m_store.apply(ev);
    if (m_terminal) rerenderLocked();
}

bool CLFViewTerminalAdapter::appendSubagentNotice(
    const CLF::CLFView::CLFSubagentNoticeInput& input) {
    CLF::CLFView::CLFViewBlock b = CLF::CLFView::makeSubagentNoticeBlock(input);
    CLF::CLFView::CLFViewEvent ev;
    ev.m_kind = CLF::CLFView::CLFViewEventKind::BlockClosed;
    ev.m_block = std::move(b);
    std::lock_guard<std::mutex> lk(m_mutex);
    const bool applied = m_store.apply(ev);
    if (applied && m_terminal) rerenderLocked();
    return applied;
}

} // namespace CLF::CLFTUI
