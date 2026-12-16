// CLFRepl.hpp — REPL 交互循环 (FTXUI 全帧驱动)
// 命令分发 → CLFCommandDispatcher; 输入+渲染 → FTXUI Loop + Modal
//
// example:
//   CLFAgentLoop agent(config);
//   CLFRepl repl(agent, historyDir);
//   return repl.run();

#pragma once

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "CLFTUI/CLFAnsiParser.hpp"  // m_lastRowSegments 完整类型（渲染样式分段）
#include "CLFTUI/CLFSelectionModel.hpp"
#include "CLFTUI/CLFTerminal.hpp"   // ContentSnapshot 值成员需要完整类型
#include "CLFTUI/CLFTipsBar.hpp"    // A5：Tips 行（unique_ptr 成员）
#include "CLFView/CLFActivityHub.hpp" // V2a 活动源聚合（值成员）
#include "CLFTUI/CLFTerminalEventAdapter.hpp"  // 事件化重构装配（unique_ptr 成员）
#include "CLFCore/CLFPasserby.hpp" // 会话节奏观察器（值成员）
#include "CLFCore/CLFBackgroundNoticeQueue.hpp"   // B：后台完成通知 pending/inflight/retry
#include "CLFCore/CLFSubagentNoticeQueue.hpp"     // S4：子任务通知 pending/deferred/inflight/retry
#include "CLFCore/CLFSessionWriter.hpp"   // 事件化重构分册 2：落库订阅者装配
#include "CLFTypes/CLFTypes.hpp"   // CLFTodoItem（buildTodoPanelLines 参数）

namespace CLF::CLFCore { class CLFAgentLoop; class CLFPluginManager; class CLFBackgroundShellManager; class CLFSubagentManager; struct CLFTurnOutcome; struct CLFTurnInput; }
namespace CLF::CLFTypes { class ICLFOutput; class CLFEventBus; }

namespace CLF::CLFTUI {

class CLFCommandDispatcher;
class CLFAsyncSubmit;
class CLFViewTerminalAdapter;

// 任务面板行（设计-任务清单UI显示 §4.2，2026-09-02）
struct CLFTodoPanelLine {
    std::string  text;
    ftxui::Color color;
};

// 任务面板行构建（纯函数，可单测，qa_CLFTodoPanel）
// 入口检查：空清单 / panelDone（已收尾）→ 返回空行集（面板零占用）
// 图标与颜色：in_progress=⏳ CyanLight / completed=✓ GreenLight / pending=○ GrayDark
// 溢出截断：>10 项时末行"… 还有 N 项"；空内容显示"(无内容)"兜底
// example:
//   auto lines = buildTodoPanelLines(agent.getTodos(), agent.isTodoPanelDone());
std::vector<CLFTodoPanelLine> buildTodoPanelLines(
    const std::vector<CLF::CLFCore::CLFTodoItem>& todos, bool panelDone);

// subagent S0 §3.1 Repl 打印规则（纯函数，可单测）：返回需要 emitContent 的文本，
// 空串 = 不打印。Completed/CapReached 仅非流式打印 m_text；Error 一律
// "[Error] " + m_error；Interrupted 不打印。
std::string replTurnOutputText(const CLF::CLFCore::CLFTurnOutcome& outcome, bool stream);

class CLFRepl {
public:
    // 2.2c：pluginManager 注入 /plugin 命令（可空 = 无插件管理）
    CLFRepl(CLF::CLFCore::CLFAgentLoop& agent, const std::string& historyDir,
            CLF::CLFTypes::ICLFOutput* output = nullptr,
            CLF::CLFCore::CLFPluginManager* pluginManager = nullptr,
            CLF::CLFCore::CLFBackgroundShellManager* backgroundShell = nullptr,
            CLF::CLFCore::CLFSubagentManager* subagents = nullptr,
            // UI 设计 v1.2 V1-C：rich 视图接线（默认 false=旧 FTXUI 转录路径，
            // 既有 qa 不受影响；main 按 resolveUi 的有效 render_mode 传入）。
            bool richView = false,
            bool colorEnabled = false,
            bool verboseUi = false,
            bool activityBar = true);
    ~CLFRepl();

    int  run();
    void submit(const std::string& input);
    void cycleMode();
    // Ctrl+O：rich 视图全局 compact/detailed 切换（同一 store 重渲染；返回是否已处理）。
    // legacy/plain 无 view adapter 时返回 false（不吞普通输入路径）。
    bool toggleDetailedView();
    // F2：rich 视图展开/关闭 active 任务面板（只读 Hub 快照；不打断输入/确认）。
    bool toggleActivityPanel();
    bool activityPanelOpen() const { return m_activityPanelOpen; }
    // B：后台完成唤醒泵（InputHandler 在 Event::Custom + idle 时调用；qa 直接驱动）
    bool pollBackgroundWake(CLFAsyncSubmit& asyncSubmit);
    // S4：子任务完成唤醒泵（InputHandler idle 时在主线程调用；qa 可直接驱动）
    bool pollSubagentWake(CLFAsyncSubmit& asyncSubmit);
    // 拖选自动滚动开关（2026-09-20 记事本式边缘滚动）：选区激活时开启、
    // 清除/松手时关闭——50ms 定时器仅在开启时 PostEvent(dragTickEvent)
    void setDragAutoScroll(bool on) { m_dragAutoScroll.store(on); }

private:
    // 批次 A1：Renderer/CatchEvent 闭包已拆至 CLFReplView / CLFInputHandler——
    // 二者经 friend 访问本类渲染/事件状态（纯搬移，状态驻留不变；C4 才做封装收敛）
    friend class CLFReplView;
    friend class CLFInputHandler;

    void printBanner();
    // B 后台 shell 唤醒（InputHandler friend 调用）/通知注入
    bool hasBackgroundWakeWork() const;
    void submitBackgroundTurn(const CLF::CLFCore::CLFTurnInput& input);
    void clearBackgroundQueues();
    void submitSubagentTurn(const CLF::CLFCore::CLFTurnInput& input);
    void clearSubagentQueues();

    CLF::CLFCore::CLFAgentLoop& m_agent;
    CLF::CLFTypes::ICLFOutput*  m_output;
    std::string m_historyDir;
    std::unique_ptr<CLFCommandDispatcher> m_dispatcher;
    // 事件化重构（分册 1 步骤 2 / 分册 2 §2.3）装配：
    // 声明顺序 = 析构逆序的保证——bus 先声明（最后析构），writer/adapter/
    // TipsBar 析构退订时 bus 仍有效
    std::unique_ptr<CLF::CLFTypes::CLFEventBus> m_eventBus;
    std::unique_ptr<CLFTerminalEventAdapter>    m_eventAdapter;
    // rich 视图适配器（仅 richView 且输出为 CLFTerminal 时创建）；声明在 bus 之后，
    // 析构先退订；legacy adapter 此时 suppressTranscript 只保留确认/状态/历史职责。
    std::unique_ptr<CLFViewTerminalAdapter>     m_viewAdapter;
    std::unique_ptr<CLF::CLFCore::CLFSessionWriter> m_sessionWriter;
    // A5：Tips 行（输入框上方；ticker 构造即启动，析构即停）
    std::unique_ptr<CLFTipsBar> m_tipsBar;
    // TUI 侧计时文案副本（设计 1.4：显示文案归 UI；默认值与 AgentLoop
    // 构造默认一致——labels 定制化留后续瘦身批）
    CLF::CLFCore::CLFTimerLabels m_timerLabels;
    CLF::CLFCore::CLFPasserby m_passerby;   // 会话节奏观察器（构造于 m_output 之后）
    CLF::CLFCore::CLFBackgroundShellManager* m_backgroundShell = nullptr;  // 非拥有（可空）
    CLF::CLFCore::CLFBackgroundNoticeQueue m_bgNotices;  // pending/inflight/retry（线程安全）
    std::atomic<bool> m_bgWakePending{false};            // 后台 wake 回调 latch
    CLF::CLFCore::CLFSubagentManager* m_subagents = nullptr;   // 非拥有（可空）
    CLF::CLFCore::CLFSubagentNoticeQueue m_subNotices;
    std::atomic<bool> m_subWakePending{false};

    // V2a Activity：SubagentManager 只读源注册到 Hub（构造注册/析构注销）；
    // F2 面板状态与 ActivityBar 开关仅影响 rich 视图。泵只在 UI 主线程/render 调用。
    CLF::CLFView::CLFActivityHub m_activityHub;
    CLF::CLFView::CLFActivityHub::SourceId m_activitySourceId = 0;
    CLF::CLFView::CLFActivityHub::SourceId m_bgActivitySourceId = 0;
    bool m_activityBarEnabled = true;
    bool m_activityPanelOpen = false;

    // 快捷键状态
    std::chrono::steady_clock::time_point m_lastEscTime;   // 双击退出计时
    // B2 修复 (b)（2026-09-23）：中断后 800ms 冷却——修复越快越危险
    // （中断后回合 ~50ms 即空闲，连按 ESC 习惯会命中双击退出）
    std::chrono::steady_clock::time_point m_interruptCooldownUntil;
    bool        m_justInterrupted = false;  // ESC 中断标记（Renderer 剥离 CPR 残留）
    bool        m_needRestoreInput = false; // 中断后需恢复上次提交的输入
    int         m_escCleanupFrames = 0;     // ESC 后持续剥离 CPR 的帧数
    std::string m_lastSubmittedInput;       // 上一次提交的原始输入
    bool        m_showThinking = false;  // Ctrl+T 切换思考过程显示（F7 注释修正）
    std::atomic<bool> m_cuaConfirmCancelRequested{false}; // F12 取消 pending CUA 输入确认

    // 输入历史（第 3 批）
    std::vector<std::string> m_inputHistory;
    int m_historyIndex = -1;       // -1 = 不在历史浏览中
    std::string m_historyDraft;     // 进入历史前正在编辑的文字（↓到底时恢复）
    // P2-1/R5: 折叠块切换后保持折叠行可见
    bool        m_foldJustToggled = false;
    // P2-3: 时间戳跨日判定（"YYYY-MM-DD"）
    std::string m_lastTsDate;
    // 选区（复制粘贴功能修改 M2）：快照/行映射/行文本每帧重建，主线程独占
    CLFSelectionModel m_selection;
    CLFTerminal::ContentSnapshot m_lastSnapshot;
    std::vector<RowInfo>     m_lastRowMap;
    std::vector<std::string> m_lastRowTexts;   // clean 文本（转义已剥——选区坐标/复制空间）
    std::vector<int>         m_lastRowStyles;  // 0=无 1=绿 2=红 3=dim
    // 渲染样式分段（与 m_lastRowTexts 平行；空 = 无样式直通）
    std::vector<std::vector<CLFAnsiSegment>> m_lastRowSegments;
    // 拖选自动滚动开关（定时器线程读、主线程写；2026-09-20）
    std::atomic<bool> m_dragAutoScroll{false};
};

} // namespace CLF::CLFTUI
