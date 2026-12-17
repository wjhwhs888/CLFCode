// CLFViewTerminalAdapter.hpp — rich 模式：领域事件 → Projector → ViewStore → 渲染行
//
// V1-C 接线（设计 v1.2 §2.1/§十三）：
//   - 订阅 CLFEventBus Lossless + Coalescing，和 legacy CLFTerminalEventAdapter 并行；
//     rich 模式下 legacy adapter 的转录渲染被抑制（仍处理确认/状态计时/历史等）。
//   - 每条领域事件经 CLFUiProjector → CLFViewEvent → CLFViewStore.apply；随后用
//     CLFViewRenderer 把整份 store 快照重渲染为纯文本行 + 语义 tone，经受控 SGR
//     写成 CLFTerminal 的 view 转录层（CLFTerminal::setViewTranscript，整体替换，
//     不是追加旧文本——因此同块就地收敛/流式替换不重复）。
//   - colorEnabled=false 时不注入任何 ANSI 色码，并使用 ASCII 标题前缀 fallback。
//   - 尚未接：Ctrl+O 详细切换、ui.verbose、活动条、DiffCard、详情上限、主题。
//
// example:
//   CLFViewTerminalAdapter view(&bus, terminal, colorEnabled);
//   // bus 上事件自动更新 terminal 的 view 转录层；ReplView 下一帧读取快照渲染。

#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "CLFTypes/CLFEventBus.hpp"
#include "CLFView/CLFUiProjector.hpp"
#include "CLFView/CLFSubagentNoticeView.hpp"
#include "CLFTUI/CLFViewStore.hpp"
#include "CLFTUI/CLFViewRenderer.hpp"

namespace CLF::CLFTUI {

class CLFTerminal;

class CLFViewTerminalAdapter {
public:
    CLFViewTerminalAdapter(CLF::CLFTypes::CLFEventBus* bus,
                           CLFTerminal* terminal,
                           bool colorEnabled,
                           bool verbose = false);
    ~CLFViewTerminalAdapter();

    CLFViewTerminalAdapter(const CLFViewTerminalAdapter&) = delete;
    CLFViewTerminalAdapter& operator=(const CLFViewTerminalAdapter&) = delete;

    // 清空视图（/clear、新会话）：store/projector 与 terminal view 转录层同时清。
    void reset();
    const CLFViewStore& store() const noexcept { return m_store; }

    // Ctrl+O：切整个 transcript 的 compact/detailed 投影（同一 store，不另建块）。
    // 返回切换后的 detailed 状态；可在流式/busy 时调用（mutex 与事件串行）。
    bool toggleDetailed();
    void setDetailed(bool detailed);
    bool isDetailed() const;
    bool isVerbose() const noexcept { return m_verbose; }   // 启动期只读，无锁

    // rich 命令响应：把一段输出作为有序 CommandOutput 终态块追加到同一 store
    // （在已有转录之后、后续回合之前），整份重渲染；不改 Projector/块模型。
    // Repl 只传 CLFTerminal 命令捕获的原样纯文本（内部 strip ANSI + 净化）。
    void appendCommandOutput(const std::string& text);

    // §13.6 类型化 subagent 完成通知（仅 UI 泵线程经批准 tap drain 后提交）。
    // 构造独立 SubagentNotice 终态块；同任务同终态稳定 noticeId 幂等不重复。
    bool appendSubagentNotice(const CLF::CLFView::CLFSubagentNoticeInput& input);

private:
    void onEvent(const CLF::CLFTypes::CLFAgentEvent& ev);
    void rerenderLocked();

    CLF::CLFTypes::CLFEventBus* m_bus = nullptr;
    CLFTerminal* m_terminal = nullptr;
    bool m_colorEnabled = false;
    bool m_detailed = false;   // Ctrl+O 投影（同一 store，不产生第二套块）
    bool m_verbose = false;    // ui.verbose 启动期 bool：工具安全 copyText 实时内联（仅 rich）
    unsigned long long m_commandSeq = 0;   // CommandOutput 块单调身份（reset 后继续递增，不重用）
    CLF::CLFView::CLFUiProjector m_projector;
    CLFViewStore m_store;
    mutable std::mutex m_mutex;
    CLF::CLFTypes::CLFSubscription m_semanticSub;
    CLF::CLFTypes::CLFSubscription m_deltaSub;
};

} // namespace CLF::CLFTUI
