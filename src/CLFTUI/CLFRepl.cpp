// CLFRepl.cpp — REPL 主循环 (FTXUI 全帧驱动)
// 快捷键处理: 第 1 批（核心输入输出）已实现
//
// 批次 A1（2026-09-03）：run() 两个巨型闭包已拆出——
//   Renderer  → CLFReplView（渲染/行映射/选区命中）
//   CatchEvent → CLFInputHandler（按键分发/粘贴/确认/选区/历史）
//   本文件瘦壳 = run 编排 + 组件装配 + 生命周期收尾（A1-5 取证划界）

#include "CLFTUI/CLFRepl.hpp"
#include "CLFTypes/CLFPeriodicTimer.hpp"   // 拖选自动滚动定时（2026-09-20）
#include "CLFTypes/CLFTextUtil.hpp"   // splitLines（多行输入逐行着色）
#include "CLFTypes/CLFPlatform.hpp"   // 平台层收敛（2026-09-23）：setRawInputMode 原语
#include "CLFTypes/ICLFOutput.hpp"
#include "CLFTUI/CLFAsyncSubmit.hpp"
#include "CLFTUI/CLFClipboard.hpp"
#include "CLFTUI/CLFCommandDispatcher.hpp"
#include "CLFTUI/CLFInputHandler.hpp"
#include "CLFTUI/CLFInputWrap.hpp"
#include "CLFTUI/CLFPasteCoalescer.hpp"
#include "CLFTUI/CLFReplView.hpp"
#include "CLFTUI/CLFSelectionModel.hpp"
#include "CLFTUI/CLFConfirmBar.hpp"
#include "CLFTUI/CLFScrollView.hpp"
#include "CLFTUI/CLFTerminal.hpp"
#include "CLFTUI/CLFViewTerminalAdapter.hpp"
#include "CLFView/CLFSubagentNoticeView.hpp"   // §13.6 类型化通知纯视图构造
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFCore/CLFComputerUsePrompt.hpp"
#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFSkillLoader.hpp"
#include "CLFCore/CLFSubagentManager.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>

#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#endif

namespace CLF::CLFTUI {
using namespace CLF::CLFCore;

// ============================================================================
// 任务面板行构建（设计-任务清单UI显示 §4.2，2026-09-02）
// ============================================================================

std::vector<CLFTodoPanelLine> buildTodoPanelLines(
    const std::vector<CLFTodoItem>& todos, bool panelDone) {
    std::vector<CLFTodoPanelLine> lines;
    if (todos.empty() || panelDone) return lines;   // 入口检查（§4.2 第 1 条）

    size_t completed = 0;
    bool hasInProgress = false;
    size_t firstPending = todos.size();   // 第一个 pending 的索引（无则哨兵）
    for (size_t i = 0; i < todos.size(); ++i) {
        if (todos[i].m_status == "completed") {
            ++completed;
        } else if (todos[i].m_status == "in_progress") {
            hasInProgress = true;
        } else if (todos[i].m_status == "pending" && firstPending == todos.size()) {
            firstPending = i;
        }
    }

    // 标题行：📋 任务清单 n/total（执行中形态；全完成收尾走 T6，面板随即清空）
    lines.push_back({
        "📋 任务清单 " + std::to_string(completed) + "/" + std::to_string(todos.size()),
        ftxui::Color::Default});

    // 逐项（>10 截断，§3.2 溢出处理）
    const size_t showCount = std::min<size_t>(todos.size(), 10);
    for (size_t i = 0; i < showCount; ++i) {
        const auto& t = todos[i];
        std::string icon;
        ftxui::Color color;
        // 进行中 = 模型报告的 in_progress 优先；模型未报告时 agent 层兜底推断：
        // 第一个 pending 项以进行中样式显示（不教模型、不伪造数据——仅显示层推断，
        // 2026-09-21 用户定调"agent 层面兜底，不干扰模型"；未知状态不被推断）
        const bool showInProgress = t.m_status == "in_progress" ||
            (t.m_status == "pending" && !hasInProgress && i == firstPending);
        if (showInProgress) {
            icon = "⏳"; color = ftxui::Color::CyanLight;
        } else if (t.m_status == "completed") {
            icon = "✓";  color = ftxui::Color::GreenLight;
        } else {
            icon = "○";  color = ftxui::Color::GrayDark;   // pending：灰显；未知状态按 pending 兜底
        }
        const std::string content = t.m_content.empty() ? "(无内容)" : t.m_content;
        lines.push_back({"   " + icon + " " + content, color});
    }
    if (todos.size() > 10) {
        lines.push_back({
            "   … 还有 " + std::to_string(todos.size() - 10) + " 项",
            ftxui::Color::GrayDark});
    }
    return lines;
}

// ============================================================================
// 构造 / 析构
// ============================================================================

CLFRepl::CLFRepl(CLF::CLFCore::CLFAgentLoop& agent, const std::string& historyDir,
                 CLF::CLFTypes::ICLFOutput* output,
                 CLF::CLFCore::CLFPluginManager* pluginManager,
                 CLF::CLFCore::CLFBackgroundShellManager* backgroundShell,
                 CLF::CLFCore::CLFSubagentManager* subagents,
                 bool richView, bool colorEnabled, bool verboseUi, bool activityBar)
    : m_agent(agent)
    , m_output(output)
    , m_historyDir(historyDir)
    , m_dispatcher(std::make_unique<CLFCommandDispatcher>(
          agent, historyDir, output, nullptr, pluginManager))
    , m_passerby(m_output)
    , m_backgroundShell(backgroundShell)
    , m_subagents(subagents) {
    // J3: jsonl 会话文件目录注入（beginSessionFile 建文件用，设计 §3.9）
    m_agent.setHistoryDir(historyDir);
    if (m_dispatcher) m_dispatcher->setBackgroundShellManager(backgroundShell);
    if (m_dispatcher) m_dispatcher->setSubagentManager(subagents);
    // 事件化重构装配（分册 1 §3.4 + 分册 2 §2.3）：
    // bus 创建 → adapter 订阅 → writer 落库订阅（产生就存盘）→ agent 注入
    // （双轨发射）。writer 经门面 lambda 查询活动文件——不暴露内部
    // CLFSessionFileCtx
    m_eventBus = std::make_unique<CLF::CLFTypes::CLFEventBus>();
    m_activityBarEnabled = activityBar;
    if (m_subagents) {
        // 非拥有别名：main 保证 SubagentManager 长于 Repl；析构先注销再释放其他成员。
        std::shared_ptr<CLF::CLFTypes::ICLFActivitySource> src(
            static_cast<CLF::CLFTypes::ICLFActivitySource*>(m_subagents),
            [](CLF::CLFTypes::ICLFActivitySource*) {});
        m_activitySourceId = m_activityHub.registerSource(std::move(src));
        m_activityHub.pump();   // 接受初始空快照
    }
    if (m_backgroundShell) {
        std::shared_ptr<CLF::CLFTypes::ICLFActivitySource> bgSrc(
            static_cast<CLF::CLFTypes::ICLFActivitySource*>(m_backgroundShell),
            [](CLF::CLFTypes::ICLFActivitySource*) {});
        m_bgActivitySourceId = m_activityHub.registerSource(std::move(bgSrc));
        m_activityHub.pump();   // 接受后台 shell 源初始空快照
    }
    if (m_dispatcher) {
        m_dispatcher->setActivityProvider([this] { return m_activityHub.currentItems(); });
    }
    // UI 设计 v1.2 V1-C：rich 视图只在显式请求且输出是真实 CLFTerminal 时启用；
    // mock/旧测试（richView=false）保持 legacy 输出完全不变。
    CLFTerminal* richTerminal = richView ? dynamic_cast<CLFTerminal*>(m_output) : nullptr;
    const bool useRichView = (richTerminal != nullptr);
    // 分册 2 块 1：装饰渲染启用（✻/📋/⏹/状态行自计时——core 侧对应直调
    // 已删除，观感由适配器保持逐字）；rich 模式抑制其转录文本、保留确认/计时等。
    m_eventAdapter = std::make_unique<CLFTerminalEventAdapter>(
        m_eventBus.get(), m_output, &m_timerLabels, /*renderToOutput=*/true,
        /*suppressTranscript=*/useRichView);
    if (useRichView) {
        m_viewAdapter = std::make_unique<CLFViewTerminalAdapter>(
            m_eventBus.get(), richTerminal, colorEnabled, verboseUi);
    }
    m_sessionWriter = std::make_unique<CLF::CLFCore::CLFSessionWriter>(
        m_eventBus.get(),
        [this]() { return m_agent.getActiveSessionFile(); });
    m_agent.setEventBus(m_eventBus.get());
    // 统一确认/模型提问：ConsentManager 与 ask_user_question 共用底部交互；
    // Repl 只做事件总线 UI 桥，不再自行保存授权。
    static std::atomic<uint64_t> s_interactionSeq{0};
    auto askUi = [bus = m_eventBus.get()](const CLF::CLFCore::CLFInteractionPrompt& prompt) {
        CLF::CLFTypes::CLFAgentEvent req;
        req.m_type = CLF::CLFTypes::CLFEventType::ConfirmRequested;
        req.m_requestId = "interaction-" + std::to_string(++s_interactionSeq);
        req.m_prompt = prompt.m_prompt;
        req.m_isQuestion = prompt.m_question;
        req.m_interactionType = prompt.m_actionType;
        req.m_confirmAllowSession = prompt.m_allowSession;
        req.m_questionHeader = prompt.m_header;
        for (const auto& option : prompt.m_options) {
            req.m_questionOptions.push_back(option.m_label);
            req.m_questionDescriptions.push_back(option.m_description);
        }
        req.m_questionMultiSelect = prompt.m_multiSelect;
        req.m_questionAllowFreeText = prompt.m_allowFreeText;
        CLF::CLFTypes::CLFAgentEvent reply;
        const auto waitResult = bus->publishRequestAndWaitResult(req,
            prompt.m_question ? std::chrono::seconds(305) : std::chrono::seconds(60), &reply);
        CLF::CLFCore::CLFInteractionResult result;
        if (waitResult == CLF::CLFTypes::CLFRequestWaitResult::TimedOut) {
            result.m_choice = CLF::CLFCore::CLFInteractionChoice::Timeout;
            return result;
        }
        if (!reply.m_confirmChoice.empty())
            result.m_choice = CLF::CLFCore::clfChoiceFromString(reply.m_confirmChoice);
        else
            result.m_choice = reply.m_accepted ? CLF::CLFCore::CLFInteractionChoice::AllowOnce
                                               : CLF::CLFCore::CLFInteractionChoice::Deny;
        result.m_answer = reply.m_questionAnswer;
        result.m_selected = reply.m_questionSelected;
        return result;
    };
    m_agent.getConsentManager().setUiPrompter(askUi);
    m_agent.setQuestionUiHandler(askUi);
    // CUA 逐次动作确认走同一 ConsentManager；scope = 当前窗口 opaque token。
    if (auto* cuaManager = m_agent.getComputerUseManager()) {
        cuaManager->setConfirmHandler([this](const CLFComputerUseConfirmRequest& request) {
            auto& consent = m_agent.getConsentManager();
            const std::string type = "cua." + request.m_action;
            const std::string prompt = CLF::CLFCore::formatComputerUseConfirmPrompt(
                request, consent.isGrantable(type));
            const auto choice = consent.requestPermission({type, request.m_windowToken, prompt});
            const bool f12Cancel = m_cuaConfirmCancelRequested.exchange(false);
            if (choice == CLF::CLFCore::CLFInteractionChoice::AllowOnce ||
                choice == CLF::CLFCore::CLFInteractionChoice::AllowSession)
                return CLF::CLFCore::CLFCuaConfirmDecision::Allow;
            if (choice == CLF::CLFCore::CLFInteractionChoice::Cancel && f12Cancel)
                return CLF::CLFCore::CLFCuaConfirmDecision::Cancel;
            if (choice == CLF::CLFCore::CLFInteractionChoice::Timeout)
                return CLF::CLFCore::CLFCuaConfirmDecision::Timeout;
            return CLF::CLFCore::CLFCuaConfirmDecision::Deny;
        });
    }
    // A5：Tips 行（默认 5s 轮播 / 300s 静默阈值；数据源 config/tips.txt +
    // 内置兜底）。分册 2 块 1（设计 4.2）：活动数据源切事件计数
    m_tipsBar = std::make_unique<CLFTipsBar>(m_output, 5, 300, "", true,
                                             m_eventBus.get());
}

CLFRepl::~CLFRepl() {
    // 先断开 Subagent 通知并注销源（Manager 仍由 main 拥有且更长命）。
    if (m_subagents) m_subagents->setActivityChangedNotifier(nullptr);
    if (m_backgroundShell) m_backgroundShell->setActivityChangedNotifier(nullptr);
    m_activityHub.clearDirtyNotifier();
    if (m_activitySourceId != 0) {
        m_activityHub.unregisterSource(m_activitySourceId);
        m_activitySourceId = 0;
    }
    if (m_bgActivitySourceId != 0) {
        m_activityHub.unregisterSource(m_bgActivitySourceId);
        m_bgActivitySourceId = 0;
    }
}

bool CLFRepl::toggleActivityPanel() {
    // 仅 rich 新视图启用；legacy/plain 不吞 F2 原路径。
    if (!m_viewAdapter) return false;
    m_activityPanelOpen = !m_activityPanelOpen;
    return true;
}

// ============================================================================
// run() — FTXUI 主循环（A1 瘦壳：编排 + 装配 + 生命周期收尾）
// ============================================================================

int CLFRepl::run() {
    try {
        // ANSI 转义启用（UI 启动单点调用）：CLFAnsi::s_enabled 门控 cyan/bold/
        // gray/red 包装——enable 缺失时包装为空操作（历史上 "● CLFCode:" 与
        // "❯" 无色无加粗的根因：enableAnsi 声明后全仓零调用，2026-09-08 修复）
        CLFTerminal::enableAnsi();

        // （平台层收敛 2026-09-23 步骤 6：原"启动临时文件清理"扫描 CWD 的
        // clf_cmd_stdout_*/clf_cmd_stderr_* 为死代码——写入端两平台都不在
        // CWD：Windows 用匿名管道根本不产生临时文件，POSIX 写 /tmp 且自带
        // 删除。删除死循环，消缺陷 1 双向错位）

        // ---- 初始化 FTXUI ----
        auto* terminal = dynamic_cast<CLFTerminal*>(m_output);
        // 屏幕模式定案（2026-09-09）：primary 屏幕 + 关闭 CPR 周期查询。
        // ① 转圈卡顿根因（v0.7.3 回归）：切 alt screen（Fullscreen）后 ConPTY/
        //    JediTerm 渲染路径差异致转圈掉帧——A/B 实证回 primary 转圈恢复丝滑。
        // ② 中文输入抖动根因（v0.7.3 原问题）：primary 下 FTXUI 每帧发 CPR
        //    查询（\033[6n），响应与 IME 组合渲染在 ConPTY 流内交错致每键抖动；
        //    alt screen 只是"附带跳过"CPR（Draw 的 !use_alternative_screen_ 条件），
        //    本版改为精准关闭 TrackCursorPosition(false)（3rdparty 新增开关，
        //    机理同 f49465b 实证）；首帧与 resize 保留 force 校准（app.cpp）。
        // ③ 附带收益：退出后对话保留在终端滚动历史（alt screen 行为变化撤销）。
        // ④ 转圈动画驱动：Timer 50ms（CLFAgentLoop，D4 定案）。
        // ⑤ 已知局限（用户定案"接受"）：CLion(JediTerm) 拖选鼠标 y 含内部
        //    行号计数偏移（每次启动增长，程序侧不可测）——可用
        //    CLF_MOUSE_OFFSET_Y 环境变量手动校准（CLFReplView hitTest）。
        auto  screen   = ftxui::ScreenInteractive::FullscreenPrimaryScreen();
        screen.TrackCursorPosition(false);
        if (terminal) {
            terminal->setScreen(&screen);
            terminal->clearContent();   // C4：启动重置窄操作
        }
        m_dispatcher->setOnExit([&] { screen.ExitLoopClosure()(); });
        printBanner();

        // ---- 组件声明 ----
        CLFAsyncSubmit  asyncSubmit;
        // 2.2c：busy 判定注入（/plugin unload/reload 的 quiesce 依据——
        // asyncSubmit 是 run() 局部对象，经 setter 延迟绑定，同 onExit 模式）
        m_dispatcher->setBusyChecker([this, &asyncSubmit] {
            return asyncSubmit.busy()
                || (m_backgroundShell && m_backgroundShell->activeCount() > 0)
                || (m_subagents && m_subagents->activeCount() > 0);
        });
        if (m_backgroundShell) {
            m_backgroundShell->setWakeCallback([this, &screen] {
                m_bgWakePending.store(true);
                screen.PostEvent(ftxui::Event::Custom);
            });
            m_backgroundShell->setActivityChangedNotifier([this] {
                m_activityHub.notifyChanged(m_bgActivitySourceId);
            });
        }
        if (m_subagents) {
            m_subagents->setWakeCallback([this, &screen] {
                m_subWakePending.store(true);
                screen.PostEvent(ftxui::Event::Custom);
            });
            // V2a：Manager 每次发布新活动快照后锁外通知 Hub dirty；Hub 的
            // 唤醒只 PostEvent，真正 current()/pump 在 UI 主线程 render 前做。
            m_subagents->setActivityChangedNotifier([this] {
                m_activityHub.notifyChanged(m_activitySourceId);
            });
        }
        m_activityHub.setDirtyNotifier([&screen] {
            screen.PostEvent(ftxui::Event::Custom);
        });
        asyncSubmit.setOnIdle([this, &screen] {
            if (hasBackgroundWakeWork()) screen.PostEvent(ftxui::Event::Custom);
        });
        // 粘贴合并器：窗满定时线程经 PostEvent(Custom) 唤醒主循环消费
        CLFPasteCoalescer pasteCoalescer(
            [&] { screen.PostEvent(ftxui::Event::Custom); });
        // 拖选自动滚动定时器（2026-09-20 记事本式边缘滚动）：50ms 常开，
        // 仅选区激活期（setDragAutoScroll）PostEvent(dragTickEvent)——
        // 空闲不 PostEvent 零渲染开销；tick 经 InputHandler 选区态分支
        // 判定贴顶/越底 → 滚动 + 选区扩展
        CLF::CLFTypes::CLFPeriodicTimer dragScrollTimer(
            std::chrono::milliseconds(50), [&] {
                if (m_dragAutoScroll.load(std::memory_order_relaxed))
                    screen.PostEvent(dragTickEvent());
                if (hasBackgroundWakeWork())
                    screen.PostEvent(ftxui::Event::Custom);
            });

        ftxui::InputOption inputOpt;
        inputOpt.multiline = true;  // 多行显示（Ctrl+N 换行后可见多行）
        // 光标须为引用型 Ref（指针构造）：拥有型 Ref(T t) 在 Input 内部是副本，
        // restore/历史导航对 *cursorPos 的直接赋值不同步到 Input，其光标停在旧位置
        // 导致后续粘贴字符插在 '\n' 之前、首两行渲染合并（验收实证，字节级定位）
        int cursorPosValue = 0;
        ftxui::Ref<int> cursorPos(&cursorPosValue);
        inputOpt.cursor_position = cursorPos;  // ↑/↓ 历史导航需要光标位置
        std::string inputText;
        // 自定义渲染：去除聚焦时的背景色；同时为超过终端宽度的单行做显示层软换行。
        // 输入模型仍是原始inputText/cursorPosValue：不插入实际换行、不提交额外字符。
        // 未超宽（含普通显式Ctrl+N多行）继续用FTXUI原state.element，保持其选区等细节。
        inputOpt.transform = [&inputText, &cursorPosValue](ftxui::InputState state) -> ftxui::Element {
            if (inputText.empty()) return state.element;
            const int termW = CLFTerminal::getTerminalWidth();
            if (termW <= 1) return state.element;   // 宽度未知时保留原生横向滚动
            const CLFInputDisplayLayout layout =
                layoutInputDisplay(inputText, cursorPosValue, std::max(1, termW - 1));
            if (!layout.m_softWrapped) return state.element;
            ftxui::Elements rows;
            rows.reserve(layout.m_rows.size());
            for (std::size_t r = 0; r < layout.m_rows.size(); ++r) {
                const auto& row = layout.m_rows[r];
                if (static_cast<int>(r) != layout.m_cursorRow) {
                    rows.push_back(ftxui::text(row.m_text));
                    continue;
                }
                if (layout.m_cursorBegin == layout.m_cursorEnd) {
                    ftxui::Element tail = ftxui::text(" ");
                    if (state.focused) tail = tail | ftxui::focusCursorBar;
                    rows.push_back(ftxui::hbox({ftxui::text(row.m_text), std::move(tail)}) | ftxui::xflex);
                    continue;
                }
                ftxui::Elements segments;
                if (layout.m_cursorBegin > 0)
                    segments.push_back(ftxui::text(row.m_text.substr(0, layout.m_cursorBegin)));
                ftxui::Element glyph = ftxui::text(
                    row.m_text.substr(layout.m_cursorBegin, layout.m_cursorEnd - layout.m_cursorBegin));
                if (state.focused) glyph = glyph | ftxui::focusCursorBar;
                segments.push_back(std::move(glyph));
                if (layout.m_cursorEnd < static_cast<int>(row.m_text.size()))
                    segments.push_back(ftxui::text(row.m_text.substr(layout.m_cursorEnd)));
                rows.push_back(ftxui::hbox(std::move(segments)) | ftxui::xflex);
            }
            return ftxui::vbox(std::move(rows)) | ftxui::frame;
        };
        // 拖选复制（2026-09-23 输入框 copy-on-select）：与显示区同机制同
        // 手感——左键拖选 → 反色高亮 → 松手自动复制，消除"一个界面两套
        // 复制逻辑"；键盘 Ctrl+C 继续作"busy 中断"用，互不冲突
        inputOpt.on_select = [&inputText](std::string selected) {
            if (!selected.empty()) {
                CLFClipboard::write(selected);
            }
        };

        auto input = ftxui::Input(&inputText, "❯ ", inputOpt);
        auto root  = ftxui::Container::Vertical({input});
        root->SetActiveChild(input);
        // 暂不调 TakeFocus(): FTXUI v7 可能内部发 DSR 查询光标位置，
        //   终端 CPR 响应 \033[1;1R 会与用户 ESC 的 \033 在 stdin 合并
        // input->TakeFocus();

        CLFConfirmBar confirmBar;

        // ---- 事件调试日志（取证用，按需开启 CLF_DEBUG_EVENTS=1） ----
        // 独立追加文件：CLFLogger 的 clf_agent.log 每会话覆盖，取证需跨会话保留
        const bool kDbgEvents = (std::getenv("CLF_DEBUG_EVENTS") != nullptr);
        auto dbgEvt = [&](const std::string& msg) {
            if (!kDbgEvents) return;
            std::ofstream f("doc/log/clf_events.log", std::ios::app);
            if (f) f << msg << std::endl;
        };
        // 控制字符转义（日志中区分 \n \r 等）
        auto escDbg = [](const std::string& s) {
            std::string o;
            for (char c : s) {
                if (c == '\n') o += "\\n";
                else if (c == '\r') o += "\\r";
                else if (c == '\033') o += "\\e";
                else o += c;
            }
            return o;
        };

        // ---- A1 拆分装配：Renderer → CLFReplView / CatchEvent → CLFInputHandler ----
        CLFReplView view(*this, terminal, inputText, input, confirmBar,
                         asyncSubmit, dbgEvt, escDbg);
        auto ui = ftxui::Renderer(root, [&] {
            // UI 主/渲染线程唯一泵：只拉原子快照/小向量，不等 Manager 锁。
            if (m_activityHub.isDirty()) m_activityHub.pump();
            return view.render();
        });
        CLFInputHandler inputHandler(*this, terminal, view, inputText, cursorPos,
                                     input, &screen, asyncSubmit, pasteCoalescer,
                                     dbgEvt, escDbg);
        auto handler = ftxui::CatchEvent(ui, [&](ftxui::Event e) {
            return inputHandler.handle(e);
        });

        // ---- 运行 ----
        // 原始输入模式（平台层收敛 2026-09-23 → CLFPlatform::setRawInputMode）：
        // 关闭 ENABLE_PROCESSED_INPUT——FTXUI 设置控制台模式时未清除该位
        // （3rdparty app.cpp:617-624 只动 echo/line/VT/window 四位），该位开启时
        // 系统把 Ctrl+C 转成 CTRL_C_EVENT 信号，FTXUI 的 SIGINT 处理器直接退出
        // 主循环——事件永远到不了应用层（验收实证：选区态 Ctrl+C 复制失效、
        // 应用直接退出）。清除后 Ctrl+C 以 0x03 字符事件到达 CatchEvent
        CLF::CLFCore::CLFPlatform::setRawInputMode();
        screen.Loop(handler);
        if (m_subagents) m_subagents->setActivityChangedNotifier(nullptr);
        if (m_backgroundShell) m_backgroundShell->setActivityChangedNotifier(nullptr);
        m_activityHub.clearDirtyNotifier();
        if (m_backgroundShell) m_backgroundShell->setWakeCallback(nullptr);
        if (m_subagents) m_subagents->setWakeCallback(nullptr);
        asyncSubmit.setOnIdle(nullptr);
        asyncSubmit.join();
        if (m_backgroundShell) m_backgroundShell->cancelAllAndJoin("exit");
        clearBackgroundQueues();
        if (m_subagents) m_subagents->cancelAllAndJoin("exit");
        clearSubagentQueues();
        if (terminal) terminal->setScreen(nullptr);

    } catch (const std::exception& e) {
        std::cerr << "[Fatal] Unexpected error: " << e.what()
                  << " — CLFCode terminated." << std::endl;
        return 1;
    } catch (...) {
        std::cerr << "[Fatal] Unknown exception — CLFCode terminated." << std::endl;
        return 1;
    }
    return 0;
}

// ============================================================================
// submit / confirm / cycle / printBanner
// ============================================================================

namespace {
// 品牌层块字（ANSI Shadow，"CLFCode" 7 字母；启动横幅批次 2026-09-22，
// 设计定稿 §4.5）。步骤 0 实机验证：最宽行 58 列（渲染口径）、字体 1 格
// 渲染、无缺字。仅 printBanner 消费。
const char* kBlockLogo[] = {
    "  ██████╗██╗     ███████╗ ██████╗ ██████╗ ██████╗ ███████╗",
    " ██╔════╝██║     ██╔════╝██╔════╝██╔═══██╗██╔══██╗██╔════╝",
    " ██║     ██║     █████╗  ██║     ██║   ██║██║  ██║█████╗",
    " ██║     ██║     ██╔══╝  ██║     ██║   ██║██║  ██║██╔══╝",
    " ╚██████╗███████╗██║     ╚██████╗╚██████╔╝██████╔╝███████╗",
    "  ╚═════╝╚══════╝╚═╝      ╚═════╝ ╚═════╝ ╚═════╝ ╚══════╝",
};
// 块字最小终端宽度（最宽行 58 + 4 余量；w>0 且 w<62 时跳过块字。
// getTerminalWidth 失败返回 -1 → 不降级，wrapW=78 兜底 > 58 不折行）
constexpr int kBlockLogoMinWidth = 62;
} // anonymous namespace

void CLFRepl::printBanner() {
    const std::string cwd = CLFConfigLoader::getWorkingDir();
    if (!m_output) return;   // 空指针守卫（M3-a：早退式与逐行式等价）

    // ---- 品牌层（定稿 §4.5 行 1-7）：块字 6 行 + tagline/版本 ----
    // 块字逐行独立着色（SGR 不跨行——整体包色只有首行生效；颜色在外、
    // 修饰在内的书写约定，§2.3）。窄终端降级：仅 tagline + 环境层。
    const int termW = CLFTerminal::getTerminalWidth();
    if (termW < 0 || termW >= kBlockLogoMinWidth) {
        for (const char* line : kBlockLogo)
            m_output->emitContent(
                CLFTerminal::cyanLight(CLFTerminal::bold(line)) + "\n");
    }
    // tagline + 版本同行（用户验收定稿 2026-09-22：版本紧跟 tagline 而非
    // 右对齐——宽终端下右对齐有 80+ 列空白，版本孤悬远端视觉断开）
    std::string tagline = " CLI Agent Framework for Code";
    tagline += " " + CLFTerminal::gray(CLFConfigLoader::readVersionFile());
    m_output->emitContent(tagline + "\n");

    // ---- 空行分隔（定稿 §4.5 行 8：品牌层与环境层的层级分离）----
    m_output->emitContent("\n");

    // ---- 环境层（定稿 §4.5 行 9-10）：完整路径 + skills 数 ----
    // 路径语义 = 进程启动目录（M8 裁决：不从会话文件取工作区）
    m_output->emitContent(CLFTerminal::gray(" ⎿ 工作目录: " + cwd) + "\n");
    // Q4 裁决保留 skills 数（唯一"系统装好了"的正向信号；loadFromDir
    // 调用必须保留——展示依赖该调用，M3-b）
    int sc = CLFSkillLoader::loadFromDir(CLFConfigLoader::resolvePath("data/skills"));
    if (sc > 0)
        m_output->emitContent(
            CLFTerminal::gray(" ⎿ 知识库: " + std::to_string(sc) + " skills") + "\n");
}

std::string replTurnOutputText(const CLFCore::CLFTurnOutcome& outcome, bool stream) {
    switch (outcome.m_status) {
    case CLFCore::CLFTurnOutcome::Status::Completed:
    case CLFCore::CLFTurnOutcome::Status::CapReached:
        return stream ? std::string() : outcome.m_text;
    case CLFCore::CLFTurnOutcome::Status::Error:
        return "[Error] " + outcome.m_error;
    case CLFCore::CLFTurnOutcome::Status::Interrupted:
        return std::string();
    }
    return std::string();
}

namespace {
// 领域 completion → 视图构造输入：不解析 legacy 文案；noticeId 用 taskId+终态枚举码。
CLF::CLFView::CLFSubagentNoticeInput subagentNoticeInput(
    const CLF::CLFCore::CLFSubagentCompletion& c) {
    CLF::CLFView::CLFSubagentNoticeInput in;
    in.m_taskId = c.m_info.m_taskId;
    in.m_name = c.m_info.m_name;
    in.m_text = c.m_text;
    in.m_diagnostic = c.m_diagnostic;
    in.m_cancelSource = c.m_cancelSource;
    in.m_terminalCode = static_cast<int>(c.m_info.m_status);
    switch (c.m_info.m_status) {
    case CLF::CLFCore::CLFSubagentStatus::Completed:
        in.m_status = CLF::CLFView::CLFViewBlockStatus::Ok; break;
    case CLF::CLFCore::CLFSubagentStatus::Failed:
        in.m_status = CLF::CLFView::CLFViewBlockStatus::Failed; break;
    case CLF::CLFCore::CLFSubagentStatus::Cancelled:
        in.m_status = CLF::CLFView::CLFViewBlockStatus::Cancelled; break;
    default:
        in.m_status = CLF::CLFView::CLFViewBlockStatus::Notice; break;
    }
    in.m_durationMs = c.m_durationMs;
    in.m_tokens = c.m_info.m_tokens;
    return in;
}
} // anonymous namespace

bool CLFRepl::hasBackgroundWakeWork() const {
    if (m_backgroundShell) {
        if (m_bgWakePending.load()) return true;
        if (m_backgroundShell->hasCompletions()) return true;
        if (m_backgroundShell->autoWake() && m_bgNotices.hasPending()) return true;
    }
    if (m_subagents) {
        if (m_subWakePending.load()) return true;
        if (m_subagents->hasPendingWork()) return true;
        // 取消等不走既有 completion 队列的终态也能让 UI Custom 泵 drain 新 tap。
        if (m_subagents->hasPendingSubagentNotices()) return true;
        if (m_subagents->autoWake() && m_subNotices.hasPending()) return true;
    }
    return false;
}

void CLFRepl::clearBackgroundQueues() {
    m_bgWakePending.store(false);
    m_bgNotices.clear();
}

void CLFRepl::clearSubagentQueues() {
    m_subWakePending.store(false);
    m_subNotices.clear();
}

bool CLFRepl::pollSubagentWake(CLFAsyncSubmit& asyncSubmit) {
    if (!m_subagents) return false;
    if (asyncSubmit.busy()) return false;   // 防御：调用方应只在 idle 调用
    // §13.6 已批准类型化 tap：只在 UI 泵线程 drain，rich 下提交独立
    // SubagentNotice 块；legacy/plain 不 drain（保持旧输出路径与队列语义）。
    std::vector<std::string> typedTaskIds;
    if (m_viewAdapter) {
        auto typed = m_subagents->drainSubagentNotices();
        typedTaskIds.reserve(typed.size());
        for (const auto& rec : typed) {
            auto input = subagentNoticeInput(rec.m_completion);
            typedTaskIds.push_back(input.m_taskId);
            try { (void)m_viewAdapter->appendSubagentNotice(input); } catch (...) {}
        }
    }
    auto batch = m_subagents->takeCompletions();
    const bool autoWakeOn = m_subagents->autoWake();
    std::vector<CLFCore::CLFSubagentNotice> converted;
    for (auto& c : batch) {
        auto notice = CLFCore::makeSubagentNotice(c);
        if (!notice.m_text.empty()) converted.push_back(std::move(notice));
        if (m_viewAdapter) {
            // 正常路径 typed 已在 takeCompletions 前入队/消费；极旧路径若缺 tap，
            // rich 仍用同一类型化构造展示该 completion，避免完成通知丢失。
            bool alreadyTyped = false;
            for (const auto& id : typedTaskIds) if (id == c.m_info.m_taskId) alreadyTyped = true;
            if (!alreadyTyped) {
                try { (void)m_viewAdapter->appendSubagentNotice(subagentNoticeInput(c)); } catch (...) {}
            }
        }
        if (m_output && !m_viewAdapter) {   // rich：抑制 legacy emitContent，防同一通知双打
            const std::string name = c.m_info.m_name.empty() ? c.m_info.m_taskId : c.m_info.m_name;
            std::string line;
            if (c.m_info.m_status == CLFCore::CLFSubagentStatus::Completed) {
                line = "⤷ 子任务 " + name + " 完成（" + std::to_string(c.m_durationMs / 1000)
                     + "s · " + std::to_string(c.m_info.m_tokens) + " tok）";
            } else if (c.m_info.m_status == CLFCore::CLFSubagentStatus::Failed) {
                std::string reason = c.m_diagnostic;
                const auto nl = reason.find('\n');
                if (nl != std::string::npos) reason.resize(nl);
                line = "⤷ 子任务 " + name + " 失败：" + (reason.empty() ? "未知错误" : reason);
            } else {
                line = "⤷ 子任务 " + name + " 已取消";
            }
            if (!autoWakeOn) line += "（结果将在下次输入时提供）";
            line += "\n";
            try { m_output->emitContent(line); } catch (...) {}
        }
    }
    if (!converted.empty()) m_subNotices.addPending(std::move(converted));
    m_subWakePending.store(false);
    if (!autoWakeOn) return false;
    if (!m_subNotices.hasPending()) return false;
    CLFCore::CLFTurnInput input;
    input.m_text.clear();
    input.m_notices = m_subNotices.beginTurn(/*includeDeferred=*/false);
    if (input.m_notices.empty()) return false;
    asyncSubmit.launch([this, input = std::move(input)]() mutable {
        submitSubagentTurn(input);
    });
    return true;
}

bool CLFRepl::pollBackgroundWake(CLFAsyncSubmit& asyncSubmit) {
    if (!m_backgroundShell) return false;
    if (asyncSubmit.busy()) return false;   // 防御：调用方应只在 idle 调用
    auto batch = m_backgroundShell->takeCompletions();
    std::vector<CLFBackgroundJobNotice> converted;
    const bool autoWakeOn = m_backgroundShell->autoWake();
    for (auto& c : batch) {
        const std::string text =
            formatBackgroundJobNotice(c, m_backgroundShell->options().m_noticeMaxChars);
        if (text.empty()) continue;   // Cancelled 等不通知
        converted.push_back(CLFBackgroundJobNotice{c.m_info.m_taskId, text});
        if (!autoWakeOn) {
            if (m_output) {
                const std::string label = c.m_info.m_label.empty() ? c.m_info.m_taskId
                                                                   : c.m_info.m_label;
                const char* statusText =
                    c.m_info.m_status == CLFAsyncTaskStatus::Completed ? "已完成" : "失败";
                try {
                    m_output->emitContent("⤷ 后台任务 " + c.m_info.m_taskId + " " + label + " "
                                          + statusText + "（结果将在下次输入时提供）\n");
                } catch (...) {}
            }
        }
    }
    if (!converted.empty()) m_bgNotices.addPending(std::move(converted));
    m_bgWakePending.store(false);
    if (!autoWakeOn) return false;
    if (!m_bgNotices.hasPending()) return false;
    CLFCore::CLFTurnInput input;
    input.m_text.clear();
    input.m_jobNotices = m_bgNotices.beginTurn();
    if (input.m_jobNotices.empty()) return false;
    asyncSubmit.launch([this, input = std::move(input)]() mutable {
        submitBackgroundTurn(input);
    });
    return true;
}

void CLFRepl::submitBackgroundTurn(const CLFCore::CLFTurnInput& input) {
    try {
        if (m_agent.getActiveSessionFile().empty()) {
            m_agent.beginTurnSession("后台任务");
        }
        const CLFCore::CLFTurnOutcome outcome = m_agent.runTurnEx(input);
        const std::string response =
            replTurnOutputText(outcome, m_agent.getConfig().m_stream);
        if (!response.empty() && !m_viewAdapter) {
            try {
                if (m_output) m_output->emitContent(response + "\n");
            } catch (...) {}
        }
        const auto end = m_bgNotices.completeTurn(outcome.m_inputCommitted);
        if (end == CLFCore::CLFBackgroundNoticeQueue::TurnEnd::Dropped) {
            CLFLogger::instance().warn(
                "[BackgroundShell] notice dropped after 2 uncommitted retries");
        }
    } catch (const std::exception& e) {
        CLFLogger::instance().error(
            std::string("[BackgroundShell] synthetic turn exception: ") + e.what());
        const auto end = m_bgNotices.completeTurn(false);
        if (end == CLFCore::CLFBackgroundNoticeQueue::TurnEnd::Dropped) {
            CLFLogger::instance().warn(
                "[BackgroundShell] notice dropped after 2 uncommitted retries");
        }
    }
    m_passerby.onTurnFinished();
    try {
        if (m_output) m_output->setStatus("");
        if (m_output) m_output->emitContent("\n");
    } catch (...) {}
}

void CLFRepl::submitSubagentTurn(const CLFCore::CLFTurnInput& input) {
    try {
        if (m_agent.getActiveSessionFile().empty()) {
            m_agent.beginTurnSession("子任务通知");
        }
        const CLFCore::CLFTurnOutcome outcome = m_agent.runTurnEx(input);
        const std::string response =
            replTurnOutputText(outcome, m_agent.getConfig().m_stream);
        if (!response.empty() && !m_viewAdapter) {
            try {
                if (m_output) m_output->emitContent(response + "\n");
            } catch (...) {}
        }
        const auto end = m_subNotices.completeTurn(outcome.m_inputCommitted);
        if (end == CLFCore::CLFSubagentNoticeQueue::TurnEnd::Dropped) {
            CLFLogger::instance().warn("[Subagent] notice dropped after 2 uncommitted retries");
        }
    } catch (const std::exception& e) {
        CLFLogger::instance().error(
            std::string("[Subagent] synthetic turn exception: ") + e.what());
        const auto end = m_subNotices.completeTurn(false);
        if (end == CLFCore::CLFSubagentNoticeQueue::TurnEnd::Dropped) {
            CLFLogger::instance().warn("[Subagent] notice dropped after 2 uncommitted retries");
        }
    }
    m_passerby.onTurnFinished();
    try {
        if (m_output) m_output->setStatus("");
        if (m_output) m_output->emitContent("\n");
    } catch (...) {}
}

void CLFRepl::submit(const std::string& input) {
    CLFLogger::instance().info("[Submit] entry, input="
        + (input.size() > 60 ? input.substr(0, 60) + "..." : input));

    // 回显用户输入（渲染异常不应阻塞逻辑）。rich 视图模式下由 Projector 的
    // User 块统一渲染，这里不再向 legacy 内容缓冲写回显（防双打）。
    try {
        if (m_output && !m_viewAdapter) {
            // P2-3: 用户消息行尾时间戳（跨日带日期；状态与发射点同驻 CLFRepl——R2）
            std::string tsDate = CLF::CLFCore::localDateStamp();
            bool withDate = (tsDate != m_lastTsDate);
            m_lastTsDate = tsDate;
            // 输入行视觉锚点：❯ 深青加粗锚点 + 内容浅青 + 时间戳灰（强-中-弱三级
            // 层次；多轮长输出翻页扫视时一眼定位输入内容）
            // 多行输入逐行独立着色：SGR 转义不跨行（渲染层逐行解析），单对包装
            // 只有首行生效（2026-09-08 用户实测反馈）
            std::string coloredInput;
            const auto inputLines = CLF::CLFCore::CLFTextUtil::splitLines(input, true);
            for (size_t i = 0; i < inputLines.size(); ++i) {
                coloredInput += CLFTerminal::cyanLight(inputLines[i]);
                if (i + 1 < inputLines.size()) coloredInput += "\n";
            }
            m_output->emitContent(CLFTerminal::cyan(CLFTerminal::bold("❯ "))
                                  + coloredInput
                                  + "  " + CLFTerminal::gray(CLF::CLFCore::localTimeStamp(withDate)) + "\n");
        }
    } catch (const std::exception& e) {
        CLFLogger::instance().warn(std::string("[Submit] echo failed: ") + e.what());
    }

    // 命令分发（/exit 须在此处执行 save，不能因渲染异常而跳过）
    bool handled = false;
    const std::string activeBeforeCommand = m_agent.getActiveSessionFile();
    // rich：捕获命令经 output 的直接响应，不进 legacy 基础缓冲；随后作为有序
    // CommandOutput 块追加到视图时间线（在 reset 之后，保留例如 /clear 的确认行）。
    CLFTerminal* cmdRichTerminal =
        m_viewAdapter ? dynamic_cast<CLFTerminal*>(m_output) : nullptr;
    if (cmdRichTerminal) cmdRichTerminal->beginCommandCapture();
    try {
        handled = m_dispatcher->handle(input);
    } catch (const std::exception& e) {
        CLFLogger::instance().error(std::string("[Submit] dispatcher exception: ") + e.what());
    }
    std::vector<std::string> capturedCommandLines;
    if (cmdRichTerminal) capturedCommandLines = cmdRichTerminal->endCommandCapture();

    if (handled) {
        auto startsWithCommand = [&input](const char* cmd) {
            const std::string c(cmd);
            if (input.compare(0, c.size(), c) != 0) return false;
            return input.size() == c.size() || input[c.size()] == ' '
                || input[c.size()] == '\t';
        };
        auto trimmedInput = input;
        while (!trimmedInput.empty() && (trimmedInput.back() == ' ' || trimmedInput.back() == '\t' ||
               trimmedInput.back() == '\r' || trimmedInput.back() == '\n')) trimmedInput.pop_back();
        auto isComputerSubcommand = [&trimmedInput](const char* sub) {
            const std::string prefix = std::string("/computer ") + sub;
            return trimmedInput == prefix || trimmedInput.rfind(prefix + " ", 0) == 0;
        };
        if (startsWithCommand("/clear") || startsWithCommand("/resume") ||
            startsWithCommand("/exit") || isComputerSubcommand("off") ||
            isComputerSubcommand("reset")) {
            m_agent.getConsentManager().clearAll("session lifecycle/revoke");
        }
        if (startsWithCommand("/clear") || startsWithCommand("/exit")) {
            clearBackgroundQueues();
            clearSubagentQueues();
        } else if (startsWithCommand("/resume")
                   && input.size() > std::string("/resume").size()) {
            // 带参数 /resume：成功恢复后取走 manager 的 deferred notices → pending（不自动唤醒）
            const bool restoredAnother = m_agent.getActiveSessionFile() != activeBeforeCommand;
            std::vector<CLFCore::CLFBackgroundJobNotice> recovered;
            if (m_backgroundShell) recovered = m_backgroundShell->takeRecoveredNotices();
            std::vector<CLFCore::CLFSubagentNotice> subRecovered;
            if (m_subagents) subRecovered = m_subagents->takeRecoveredNotices();
            if (restoredAnother || !recovered.empty() || !subRecovered.empty()) {
                clearBackgroundQueues();
                clearSubagentQueues();
                if (!recovered.empty()) {
                    for (const auto& n : recovered) {
                        try {
                            if (m_output) m_output->emitContent("⤷ 后台任务通知：" + n.m_text + "\n");
                        } catch (...) {}
                    }
                    m_bgNotices.addPending(std::move(recovered));
                }
                if (!subRecovered.empty()) {
                    for (const auto& n : subRecovered) {
                        try {
                            if (m_output) m_output->emitContent("⤷ 子任务通知（恢复）：" + n.m_text + "\n");
                        } catch (...) {}
                    }
                    m_subNotices.addDeferred(std::move(subRecovered));
                }
            }
        }
        // rich 视图：/clear、带参 /resume、/exit 同时清空视图 store 与转录层
        // （legacy 的确认/历史折叠等基础内容缓冲不受影响）。
        if (m_viewAdapter && (startsWithCommand("/clear") || startsWithCommand("/exit")
            || (startsWithCommand("/resume") && input.size() > std::string("/resume").size()))) {
            m_viewAdapter->reset();
        }
        if (m_viewAdapter && !capturedCommandLines.empty()) {
            std::string cmdText;
            for (const auto& line : capturedCommandLines) {
                if (!cmdText.empty()) cmdText += "\n";
                cmdText += line;
            }
            m_viewAdapter->appendCommandOutput(cmdText);
        }
        try {
            if (m_output) m_output->setStatus("");
        } catch (...) {}
        CLFLogger::instance().info("[Submit] handled by dispatcher");
        return;
    }

    // AI 对话处理
    if (!m_viewAdapter) {
        try {
            if (m_output) m_output->emitContent("\n" + CLFTerminal::cyan("● CLFCode:") + "\n ");
        } catch (...) {}
    }

    // B2：轮初会话准备收编 core（beginTurnSession 含清面板条件判定 + 懒创建，
    // UI 不再持有会话策略判定——P0-4 完整关闭）
    m_agent.beginTurnSession(input);

    try {
        CLFCore::CLFTurnInput turnInput;
        turnInput.m_text = input;
        if (m_backgroundShell) {
            turnInput.m_jobNotices = m_bgNotices.beginTurn();
        }
        if (m_subagents) {
            turnInput.m_notices = m_subNotices.beginTurn(/*includeDeferred=*/true);
        }
        const CLFCore::CLFTurnOutcome outcome = m_agent.runTurnEx(turnInput);
        const std::string response =
            replTurnOutputText(outcome, m_agent.getConfig().m_stream);
        if (!response.empty() && !m_viewAdapter) {
            try {
                if (m_output) m_output->emitContent(response + "\n");
            } catch (...) {}
        }
        if (m_backgroundShell) {
            const auto end = m_bgNotices.completeTurn(outcome.m_inputCommitted);
            if (end == CLFCore::CLFBackgroundNoticeQueue::TurnEnd::Dropped) {
                CLFLogger::instance().warn(
                    "[BackgroundShell] notice dropped after 2 uncommitted retries");
            }
        }
        if (m_subagents) {
            const auto end = m_subNotices.completeTurn(outcome.m_inputCommitted);
            if (end == CLFCore::CLFSubagentNoticeQueue::TurnEnd::Dropped) {
                CLFLogger::instance().warn("[Subagent] notice dropped after 2 uncommitted retries");
            }
        }
    } catch (const std::exception& e) {
        if (m_backgroundShell) (void)m_bgNotices.completeTurn(false);
        if (m_subagents) (void)m_subNotices.completeTurn(false);
        CLFLogger::instance().error(std::string("Fatal: ") + e.what());
        try {
            if (m_output) m_output->emitContent(
                CLFTerminal::red("✗ 异常: ") + e.what() + "\n");
        } catch (...) {}
        // F19: 异常路径无 return 点接线，Repl 侧兜底 Error
        if (m_output) m_output->setStatusKind(CLF::CLFTypes::ICLFOutput::StatusKind::Error);
        m_agent.clearContext();
    }

    // 会话节奏观察：每轮 AI 对话结束后检查（时间窗 + 轮数，进程内一次）
    m_passerby.onTurnFinished();

    auto st = m_agent.getLastToolStats();
    // J4（事件化重构分册 2 切换）：轮末 turn 行落库由 CLFSessionWriter 事件
    // 驱动（TurnFinished 到达即写）——此处差集追加调用退役，防双写
    try {
        if (m_output) m_output->setStatus("");
        if (m_output && !m_viewAdapter) m_output->emitContent("\n");
    } catch (...) {}
    CLFLogger::instance().info("[Submit] exit, tools=" + std::to_string(st.totalCalls));
}

// 分册 2 块 1（设计 5.2）：confirmDialog 删除——confirm 走总线路径
// （ConfirmRequested → 适配器 → Terminal::confirm → ConfirmResponse）

bool CLFRepl::toggleDetailedView() {
    if (!m_viewAdapter) return false;
    m_viewAdapter->toggleDetailed();
    return true;
}

void CLFRepl::cycleMode() {
    auto next = CLFSecurityPolicy::nextMode(
        CLFSecurityPolicy::modeFromString(m_agent.getSecurityModeName()));
    m_agent.setSecurityMode(next);
}

} // namespace CLF::CLFTUI
