// CLFAgentLoop.hpp — Agent 主循环调度器
// 管理工具调用 → API 调用 → 响应处理的完整流程

#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "CLFTypes/CLFTypes.hpp"
#include "CLFTypes/CLFActivity.hpp"   // 可选只读进度 observer（已批准 subagent 补充）
#include "CLFTypes/CLFToolFacts.hpp"   // CLFNoticeClass（TurnError 类型化分类）
#include "CLFTypes/CLFSessionUsage.hpp"
#include "CLFTypes/ICLFOutput.hpp"
#include "CLFCore/CLFContext.hpp"
#include "CLFCore/CLFContextWindow.hpp"
#include "CLFCore/CLFProtocolAdapter.hpp"
#include "CLFCore/CLFSystemPromptBuilder.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFSessionSummarizer.hpp"
#include "CLFCore/CLFSessionFileCtx.hpp"
#include "CLFCore/CLFSummaryCache.hpp"
#include "CLFCore/CLFTodoStore.hpp"
#include "CLFCore/CLFConsentManager.hpp"

namespace CLF::CLFNetwork { class ICLFHttpClient; class CLFThinkingIndicator; }
namespace CLF::CLFPluginApi { class ICLFFileService; }
namespace CLF::CLFTypes { class CLFEventBus; }
namespace CLF::CLFCore {

class CLFStreamAccumulator;  // 事件化重构步骤 0：流式回调拆分引用（仅声明）
class CLFComputerUseManager;  // C-high：非拥有工具执行门禁
class CLFComputerUseAttempt;

// subagent S0：结构化回合输入/终态（替代字符串 "[Interrupted]"/"[Error]" 控制流）
struct CLFTurnInput {
    std::string                        m_text;     // 用户输入（合成回合可为空）
    std::vector<CLFSubagentNotice>     m_notices;  // 在 m_text 之前注入（subtype=subagent-notice）
    std::vector<CLFBackgroundJobNotice> m_jobNotices;  // B：后台任务通知（subtype=background-job-notice）
};

struct CLFTurnOutcome {
    enum class Status { Completed, CapReached, Interrupted, Error };
    Status      m_status = Status::Completed;
    std::string m_text;                       // assistant 最终全文（流式/同步都有值）
    std::string m_error;                      // Error 诊断（不含 "[Error] " 前缀）
    bool        m_inputCommitted = false;     // 用户/通知消息是否已进入 context
};

class CLFAgentLoop {
public:
    // fileService：文件能力域服务注入（借用不拥有；阶段 2 试点时由插件管理器
    // getService 提供）；nullptr → 进程内默认实现 CLFFileServiceImpl（C1 兜底，
    // 装配点不变，默认实现由 AgentLoop 持有）
    explicit CLFAgentLoop(const CLFAgentConfig& config,
                          std::shared_ptr<CLF::CLFNetwork::ICLFHttpClient> httpClient = nullptr,
                          const CLFTimerLabels& labels = {},
                          CLF::CLFPluginApi::ICLFFileService* fileService = nullptr);
    ~CLFAgentLoop();

    // 注册工具后，m_tools 中的 handler 可能捕获 *this 的引用
    // （如 todo_write 需读写 m_todos），构成自引用。
    // 拷贝/移动会让已注册 handler 指向旧对象 → 悬垂，故显式禁用。
    CLFAgentLoop(const CLFAgentLoop&)            = delete;
    CLFAgentLoop& operator=(const CLFAgentLoop&) = delete;
    CLFAgentLoop(CLFAgentLoop&&)                 = delete;
    CLFAgentLoop& operator=(CLFAgentLoop&&)      = delete;

    // 注入输出通道 + 注册中断回调.
    // 析构时自动清空回调.
    void setOutput(CLF::CLFTypes::ICLFOutput* output);

    // 事件化重构步骤 2：注入事件总线——非空时各 Section 原 m_output 调用处
    // 并行发事件（双轨：直调保留 + 事件发射；分册 2/3 再切轨）。
    // nullptr = 不发射（既有测试/装配零改动）
    void setEventBus(CLF::CLFTypes::CLFEventBus* bus) { m_eventBus = bus; }
    // 只读访问（分册 2 块 3：cmdResume 重放 History* 事件用）
    CLF::CLFTypes::CLFEventBus* eventBus() const { return m_eventBus; }

    // 执行一轮对话（含 tool-calling 循环）
    std::string runTurn(const std::string& userInput);

    // 结构化回合入口（S0）：返回终态/最终全文/诊断/是否已提交输入；
    // m_text 在流式与同步路径均有值。runTurn 是行为逐字保持的兼容壳。
    CLFTurnOutcome runTurnEx(const CLFTurnInput& input);

    // 协作式中断（S0）：可跨线程调用。sticky 旗标 + 立即中断 + abort HTTP；
    // 若先于下一回合到达，下一回合不提交输入、不发请求，返回 Interrupted。
    // 父级 ESC 不走这里（output 的 onInterrupt 回调只置即时中断，避免误伤下回合）。
    void requestInterrupt();

    // 注册工具
    void registerTool(const CLFTool& tool);

    // 已注册工具集（2.2b 装配查重用——registerPluginTools 防御工具名冲突）
    const std::vector<CLFTool>& getTools() const { return m_tools; }

    // 清空对话上下文
    void clearContext();

    // 向当前会话注入知识库内容（系统消息级别）
    void injectSkillToContext(const std::string& skillName, const std::string& content);

    // 安全模式切换/查询
    void setSecurityMode(CLFSecurityMode mode);
    const char* getSecurityModeName() const;

    // 设置高风险工具确认回调（main.cpp 注入，返回 true 表示用户允许）
    // 回调参数为提示文本（含工具名和参数）
    void setConfirmCallback(std::function<bool(const std::string&)> callback);
    // 统一确认/会话授权模块（每个 AgentLoop 独立；子代理不共享父实例）
    CLFConsentManager& getConsentManager() { return m_consentManager; }
    const CLFConsentManager& getConsentManager() const { return m_consentManager; }
    // 模型提问 UI handler（Repl 装配；无 handler 时返回 cancelled/不可用）
    using QuestionUiHandler = std::function<CLFInteractionResult(const CLFInteractionPrompt&)>;
    void setQuestionUiHandler(QuestionUiHandler handler);
    CLFInteractionResult askUserQuestion(const CLFInteractionPrompt& prompt);

    // —— 会话持久化 ——

    // 从会话文件恢复（跳过 system 消息，重新注入 skills）。
    // 分册 2 块 3：回显重做——outEcho/collectEchoLines 删除，回显走事件
    // 重放（CLFSessionReplayer → History* 事件 → 适配器渲染），core 只做
    // 数据层重建（"与正式请求后端接收信息是一个流程"）
    bool restoreSession(const std::string& filePath);

    //待办清单读写（S2-6：随会话持久化，不独立落盘）
    // 由 todo_write 工具 handler 通过捕获的 agent 引用调用
    // C2：转发 CLFTodoStore（数据/锁随对象走）；线程模型与副本语义见 CLFTodoStore
    // example:
    //   agent.setTodos(parsedTodos);
    //   for (const auto& t : agent.getTodos()) show(t);
    std::vector<CLFTodoItem> getTodos() const { return m_todoStore.getTodos(); }
    void setTodos(std::vector<CLFTodoItem> todos) { m_todoStore.setTodos(std::move(todos)); }

    // —— 会话文件上下文（jsonl 追加式保存，设计-会话追加式保存.jsonl §3.9，2026-09-02）——
    // 所有访问全在 asyncSubmit 工作线程串行（§3.8），锁为防御性
    // C2：数据/操作已迁 CLFSessionFileCtx，以下为转发门面（UI 调用面零变化）

    // 注入历史目录（CLFRepl 构造时调用；beginSessionFile 建文件用）
    void setHistoryDir(const std::string& dir) { m_sessionFileCtx.setHistoryDir(dir); }

    // B2（2026-09-03，R1 裁决）：会话生命周期收敛 core——
    // beginTurnSession：回合开始前的会话准备（轮初两步条件判定收编）：
    //   非 resume 续写 → 清 todo 面板；无活动文件 → 懒创建。
    //   返回活动会话文件路径（失败返回空串）
    std::string beginTurnSession(const std::string& firstInput);

    // closeSessionAndReset：/clear 的会话重置序列（五原语收编）：
    //   摘要关闭会话文件 → 清续写态 → 清 todos → 清面板 → 清上下文
    void closeSessionAndReset();

    // 当前活动会话文件（空串 = 无活动文件）
    void        setActiveSessionFile(const std::string& jsonlPath);
    std::string getActiveSessionFile() const;   // 锁内拷贝（防御性）
    // subagent S2：工具 handler 与 events/writer 共用同一回合 id（同 worker 线程读取）
    std::string getCurrentTurnId() const { return m_currentTurnId; }

    // 懒创建会话文件（CLFRepl::submit 在第一条新对话输入时调用）：
    //   m_resumedFrom 非空 → 复制源文件全部行（header 原样，session_id 延续语义）
    //                        为"时间戳_标题续.jsonl"，随后清 m_resumedFrom
    //   为空            → 全新文件"时间戳_标题.jsonl"（header 含 skills 快照）
    // 返回新文件路径（失败返回空串）
    std::string beginSessionFile(const std::string& firstInput);

    // todo_write handler 在 create/update/clear 成功 setTodos 后立即调用：
    // 锁内取快照 → 追加 todo_snapshot 行 + flush（防崩溃丢进度）；失败 warn 不抛
    void appendTodoSnapshotNow();

    // 轮末由 CLFRepl::submit 调用（替换原 saveSession(false) 覆盖写）：
    // 追加 turn 行（本轮消息差集 + m_todoDirty 时的 todos 快照）→ 清 m_todoDirty
    // 无活动文件 / 本轮无消息 → 跳过；返回活动文件路径（跳过返回空串）
    std::string appendTurnLine();

    // m_todoDirty：仅 create/update/clear 置位（list 不调）；决定 turn 行是否带 todos 快照
    void markTodosDirty() { m_todoStore.markTodosDirty(); }

    // 关闭当前会话文件（/clear 用）：生成摘要 → 追加 summary 行 → 关闭（文件保留为
    // 独立会话）。摘要开关关/无效时跳过行写入。幂等（无活动文件时仅生成缓存）
    void closeSessionFileWithSummary();

    // resume 续写态（restoreSession 内部置位；/clear 与 beginSessionFile 清除）
    void              setResumedFrom(const std::string& p) { m_sessionFileCtx.setResumedFrom(p); }
    const std::string& getResumedFrom() const { return m_sessionFileCtx.getResumedFrom(); }

    // todo 面板显示开关（B3 语义定案 2026-09-03）：= 回合级 todo 面板展示生命周期
    // 状态——core 在回合边界维护、UI 只读消费：
    //   清（面板显示）：todo_write create/update
    //   置（面板隐藏）：finishTurn 全完成收尾、beginTurnSession 新回合、
    //                  closeSessionAndReset、resume（2026-09-23 用户拍板——
    //                  无条件隐藏：中断快照是陈旧状态，模型 todo_write 时
    //                  以新数据重现，D8 原"resume 非全完成显示"作废）
    // C2：已随 CLFTodoStore 迁移（B3 定案：接口保留不改名，转发实现）
    void setTodoPanelDone(bool done) { m_todoStore.setTodoPanelDone(done); }
    bool isTodoPanelDone() const      { return m_todoStore.isTodoPanelDone(); }

    // —— 查询 ——

    // 获取当前配置（/config 命令用）
    const CLFAgentConfig& getConfig() const { return m_config; }

    // 多模态 v2.4 §4.8：模型视觉能力与会话图片开关（/vision 命令与执行器门禁共用）
    bool isVisionCapableModel() const;
    bool isImageInputEnabled() const {
        return m_imageInputEnabled.load(std::memory_order_acquire);
    }
    void setImageInputEnabled(bool on);
    // v2.4 §4.11：交付观察者（非拥有；nullptr=无 CUA，不影响普通图片链）。
    void setImageDeliveryObserver(ICLFImageDeliveryObserver* observer) {
        m_imageDeliveryObserver = observer;
    }
    // C-high：由 main 装配后注入（非拥有）；Executor 对 ComputerUse 工具只走此 Manager gate。
    // 可选只读进度 observer（默认 nullptr：行为/线程/IO 完全不变）。只在子 loop
    // 的自然检查点同步上报非敏感 phase/工具注册名/真实批次计数；回调异常全吞。
    void setProgressObserver(CLF::CLFTypes::ICLFAgentProgressObserver* observer) noexcept {
        m_progressObserver.store(observer, std::memory_order_release);
    }
    void setComputerUseManager(CLFComputerUseManager* manager) { m_computerUseManager = manager; }
    CLFComputerUseManager* getComputerUseManager() const { return m_computerUseManager; }
    // F12：取消当前正在确认/执行后的 CUA 输入 Attempt（不打断普通模型请求回合）。
    bool cancelActiveComputerUseAttempt();

    // 获取上下文（/context 命令用）
    const CLFContext& getContext() const { return m_context; }

    ToolStats getLastToolStats() const { return m_lastToolStats; }

    // P2-4: 本次会话累计 token（仅统计已落定的 usage）
    long long getTotalTokensUsed() const { return m_totalTokensUsed; }
    // 2026-09-20：上一回合"本轮实际使用"token（summary 行展示口径；测试断言用）
    int getLastTurnTokens() const { return m_lastToolStats.turnTokens; }

    // 会话缓存命中统计（底部常亮参数行渲染用；与 m_totalTokensUsed 同生命周期）
    const CLF::CLFTypes::CLFSessionUsage& getSessionUsage() const { return m_sessionUsage; }

    // 中断标志只读暴露（2026-09-23 中断时效性 A 批步骤 2）：插件工具 handler 经
    // ABI isCancelled 通道查询（CLFPluginTools 装配时捕获）；指针在 AgentLoop
    // 生命周期内有效（m_tools 的 handler 与成员同寿）
    const std::atomic<bool>* interruptFlag() const { return &m_interrupted; }

    // 已注入上下文的 skill 名称列表（/skill 状态显示用）
    std::vector<std::string> getLoadedSkills() const;

    // 生成并缓存会话摘要（/exit 前由 REPL 调用）
    void generateAndCacheSummary();

    // S3-1: 自动摘要触发判定（token 预算：剩余窗口 < m_autoSummaryThreshold）
    // 先于任何 API 调用完成；受 m_contextCompression 开关控制
    bool shouldSummarize() const;

    // S3-1: compress_context 工具路径——与自动触发共用摘要生成+落盘+注入，
    // 返回摘要文本（工具结果回传模型）；开关关时返回提示文本
    std::string compressContextNow();

    // S3-2: 运行时切换主模型（不落盘，需持久化则提示用户改配置文件）
    // 按 m_modelMaxTokens 查表覆盖 m_maxTokens（未命中保持全局值）
    void setModelName(const std::string& name);

private:
    // A2：流式/同步错误重试收敛（原两处 ~25 行重复，§2.6-3.8/P1-11 后半）
    // 分类处理：致命 → ReturnError；重试耗尽 → ReturnTooMany；等待期中断 →
    // ReturnInterrupted（调用方 emitInterrupted + return）；其余 → Continue
    enum class HttpErrorAction { ReturnError, ReturnTooMany, ReturnInterrupted, Continue };
    HttpErrorAction handleHttpError(const std::string& error, int& consecutiveErrors);

    // P0-5: turn 级中断消息单点收敛——统一文案 + clearThinking + Warn 状态点
    // （9 处内联收敛至此；工具层 "⎿ ⏹ 已中断" 保持层级区分不走此路径）
    void emitInterrupted();
    // 分册 4 渲染切轨：状态点集中发射（只发事件——适配器渲染；替代 7 处
    // m_output->setStatusKind 直调）
    void emitStatus(CLF::CLFTypes::ICLFOutput::StatusKind kind);
    // 分册 4 渲染切轨：回合内错误/重试文案发射（TurnError 事件）
    void emitTurnError(const std::string& text, bool isErrorChannel,
                       CLF::CLFTypes::CLFNoticeClass noticeClass);

    // 注入系统身份提示词（构造时 + /clear 后调用）
    void injectSystemPrompt();

    // A5-concludesTurn：收尾汇聚点（设计-工具调用循环上限机制改造 §3.2.1）——
    // 自然停 / concluded-break 共用；状态点按结束原因传入（Done/Warn）。
    // 内含 todo 全完成收尾 + worked 拼接 + addMessage + 状态点 + return。
    // modelDeclaredEnd：模型自发输出了回合结束标记 → 不重复拼接 worked
    // （尊重宣告——用户拍板 2026-09-23）
    // 收尾汇聚点：S0 起总是返回 finalContent（流式也返回；由 runTurnEx 取用，
    // runTurn 兼容壳再按 m_config.m_stream 还原旧返回值）。空文本不 addMessage。
    std::string finishTurn(std::string& finalContent,
                           std::chrono::steady_clock::time_point turnStart,
                           CLF::CLFTypes::ICLFOutput::StatusKind kind,
                           bool modelDeclaredEnd = false);

    // 构建 Builder Context（injectSystemPrompt + rebuildSystemMessage 共用）
    CLFSystemPromptBuilder::Context buildSystemPromptContext() const;

    // 重建 system 消息（/skill 动态注入后调用）
    void rebuildSystemMessage();

    // ===== 事件化重构步骤 0（2026-10-13）：runTurn Section 拆分 =====
    // 纯搬移零行为变化：runTurn 瘦身为编排层，请求/工具/触顶三大段提为
    // 成员函数；以下结果类型与 RAII 辅助随拆分新增（RAII 定义见 cpp）。

    // 单次模型请求结果（requestAssistantTurn 返回；Action 指示编排层下一步）
    struct TurnRequestResult {
        enum class Action { Continue, Retry, ReturnError, ReturnInterrupted };
        Action               m_action = Action::Continue;
        std::string          m_errorText;  // ReturnError：拼接在 "[Error] " 之后
        CLFAssistantResponse m_response;   // Continue：已解析的响应
    };

    // 工具执行段结果（executeToolCalls 返回）
    struct ToolExecutionOutcome {
        bool m_interrupted = false;  // 执行后被中断（emitInterrupted 已发射）
        bool m_concluded   = false;  // 任一工具结果声明回合结束
    };

    // RAII 辅助（定义见 cpp；此处仅声明以支持 out-of-line 定义）
    class TurnTimerGuard;    // ② 回合计时器（50ms 状态行计时 + 析构停表复位）
    class TurnThinkingClock; // ③ 迭代思考计时器（1s 计数，析构即停）

    // —— Section 函数（runTurn 拆分）——
    // ① 回合准备（sticky 预取消检查/日志/摘要/notices+user 入上下文/记账/状态点）；
    // false = 预取消或摘要期被中断（emitInterrupted 已发射，m_turnInputCommitted=false）
    bool prepareTurn(const CLFTurnInput& input);
    // ④ 单次模型请求（流式/同步收敛 + 重试 + 防御 + usage）
    TurnRequestResult requestAssistantTurn(int iteration, int& consecutiveErrors,
                                           bool& modelDeclaredEnd);
    // ⑦ 工具执行段（addAssistantToolCalls + executor + 结果回填）
    ToolExecutionOutcome executeToolCalls(const std::vector<CLFToolCall>& toolCalls,
                                          const std::string& assistantContent,
                                          TurnThinkingClock& thinking,
                                          int progressIteration);
    // ⑨ 触顶收尾（wrap-up 请求 + 提示文案 + worked + Warn）→ CapReached/Interrupted
    CLFTurnOutcome runWrapUp(std::string& finalContent,
                             std::chrono::steady_clock::time_point turnStart);

    // —— 二级函数（Section 内部拆分）——
    // 请求体构造收敛（流式/同步用 m_config；wrapUp 传 stream=false 变体）
    CLFProtocolRequestBuild buildRequestBody(const CLFAgentConfig& cfg,
                                             bool stripImages = false,
                                             bool wrapUp = false) const;
    // 流式请求：日志 + postJsonStream + 回调分发 + 错误/中断早退
    TurnRequestResult streamRequest(const std::string& body, int iteration,
                                    int& consecutiveErrors,
                                    CLFAssistantResponse& parsed);
    // 单个 SSE chunk 分类处理（error/usage/content+reasoning/finish_reason）
    void handleStreamDelta(const std::string& line, CLFStreamAccumulator& acc,
                           bool& firstContent,
                           CLF::CLFNetwork::CLFThinkingIndicator& thinking,
                           bool& interrupted, bool& hadError, std::string& errorMsg);
    // 同步请求：postJson + 中断/wasAborted/错误处理
    TurnRequestResult syncRequest(const std::string& body, int& consecutiveErrors,
                                  CLFAssistantResponse& parsed);
    // 流式/同步两路径后处理收敛：自发结束标记 + usage + finish_reason 检查
    TurnRequestResult finalizeResponse(CLFAssistantResponse& parsed,
                                       bool& modelDeclaredEnd);
    // 流式中断早退点的 partial usage 提取 + 累计
    void accumulatePartialUsage(const CLFStreamAccumulator& acc);
    // 编排层中断早退单点：emitInterrupted + Interrupted outcome（无字符串哨兵）
    CLFTurnOutcome abortTurn();
    // 请求层中断早退单点：emitInterrupted + ReturnInterrupted 结果
    TurnRequestResult interruptedResult();
    // HttpErrorAction 三态 → 对应早退（流式/同步错误分支收敛）
    TurnRequestResult httpErrorResult(const std::string& error, int& consecutiveErrors);
    // 触顶 wrap-up 请求（stream=false 变体）+ 失败降级；false = 请求期被中断
    bool requestWrapUpBody(std::string& finalContent);
    // 自发结束标记防御（原 runTurn 内 lambda 提为成员，签名/体原样）
    void applySelfWorkedMark(CLFAssistantResponse& parsed, bool& modelDeclaredEnd) const;
    // W-usage 累计（原 runTurn 内 lambda 提为成员，签名/体原样）
    void accumulateUsage(const CLFAssistantResponse& usageSrc);
    // subagent S0：错误回合终态事件（turnId / m_errorText）
    void emitTurnFailed(const std::string& errorText);
    // v2.4 §4.11：responseId 通知与回合结束观察者回调
    void notifyImageResponseFinished();
    void endImageTurn(CLFImageTurnEndReason reason);

    CLFAgentConfig                    m_config;
    std::atomic<bool>                 m_imageInputEnabled{false};  // 会话 /vision 开关（默认=config.m_imageInput）
    bool                              m_imageFallbackUsed = false;  // 本回合图片相关错误已剥图兜底（sticky）
    bool                              m_lastRequestHadImages = false; // 最近请求的 manifest 是否含图片
    ICLFImageDeliveryObserver*         m_imageDeliveryObserver = nullptr;
    CLFComputerUseManager*              m_computerUseManager = nullptr;
    std::atomic<CLF::CLFTypes::ICLFAgentProgressObserver*> m_progressObserver{nullptr};
    // 只读进度上报：observer 空则立即返回；try/catch 隔离，无调度/状态副作用。
    void notifyProgress(CLF::CLFTypes::CLFActivityPhase phase, const std::string& currentStep,
                        int iteration, int completedSteps, int totalSteps) noexcept;
    // 多工具批次真实 started/finished 观测（scheduler回调，可从dispatch线程并发调用）。
    void notifyToolProgress(const std::string& name, bool finished) noexcept;
    std::mutex m_progressBatchMutex;
    int m_progressBatchIteration = -1;
    int m_progressBatchTotal = 0;
    int m_progressBatchCompleted = 0;
    std::vector<std::string> m_progressRunningTools;
    std::mutex                          m_cuaAttemptMu;
    std::shared_ptr<CLFComputerUseAttempt> m_activeCuaAttempt;
    std::uint64_t                     m_nextResponseId = 1;       // 进程内单调不复用
    std::uint64_t                     m_currentResponseId = 0;    // 当前已接受响应批
    // 一次性发送 sidecar：仅本进程内存，键(generation,captureSeq)；不持久化/不清理至退出。
    std::set<std::pair<std::uint64_t, std::uint64_t>> m_deliveredCuaCaptures;
    CLFTimerLabels                    m_labels;
    CLFContext                        m_context;
    CLFContextWindow                  m_window;    // C2b: 窗口截断策略（发 API 前 apply）
    std::shared_ptr<CLF::CLFNetwork::ICLFHttpClient> m_httpClient;
    // C1：文件能力域服务——注入借用 + 默认实现持有（ToolExecutor 每轮借用 m_fileService）
    CLF::CLFPluginApi::ICLFFileService* m_fileService = nullptr;
    std::unique_ptr<CLF::CLFPluginApi::ICLFFileService> m_fileServiceOwner;
    CLFProtocolAdapter                m_protocolAdapter;
    CLFSecurityPolicy                 m_securityPolicy;
    CLFConsentManager                 m_consentManager;
    QuestionUiHandler                 m_questionUiHandler;
    std::function<bool(const std::string&)> m_confirmCallback;
    std::vector<CLFTool>              m_tools;
    std::vector<std::string>          m_loadedSkills;
    CLFSummaryCache                   m_summaryCache;     // C2: 生成器+缓存+频控随对象
    CLFTodoStore                      m_todoStore;        // C2: todos 数据+锁+面板/脏标记随对象
    CLFSessionFileCtx                 m_sessionFileCtx;   // C2: 会话文件状态+操作随对象
    CLFSystemPromptBuilder            m_systemPromptBuilder;  // C5: 实例化（缓存随实例）

    // S3-1: 追加 summary 行落盘（摘要有效且有活动文件时；自动触发/工具/关闭共用）
    void appendSummaryLineNow();
    ToolStats                         m_lastToolStats;
    long long                         m_totalTokensUsed = 0;  // P2-4 会话累计 token
    // 2026-09-20：回合起始快照（runTurn 开头）——turnTokens = 累计 − 快照 =
    // "本轮实际使用"（summary 行展示；与累计同 R3 规则仅正常解析路径）
    long long                         m_turnStartTokens = 0;
    CLF::CLFTypes::CLFSessionUsage    m_sessionUsage;  // 会话缓存命中统计（底部常亮参数行）
    CLF::CLFTypes::ICLFOutput*        m_output = nullptr;
    std::atomic<bool>                 m_interrupted{false};
    std::atomic<bool>                 m_cancelRequested{false};  // S0 sticky 预取消旗标
    bool                              m_turnInputCommitted = false;  // S0 本回合输入是否已入上下文
    size_t                           m_lastReasoningSize = 0;  // appendThinking 增量追踪

    // —— 事件化重构步骤 2（双轨发射；nullptr = 不发射）——
    CLF::CLFTypes::CLFEventBus*      m_eventBus = nullptr;
    std::string                      m_currentTurnId;  // 本回合稳定 id（TurnStarted 起共用）
    uint64_t                         m_turnSeq = 0;    // 回合序号（单线程 runTurn 内递增）
};

} // namespace CLF::CLFCore
