// CLFToolExecutor.hpp — 工具调用执行器
// 负责工具查表、安全策略检查、用户确认、结果格式化显示
//
// 事件化重构分册 3（§3.1）：瘦身为单工具三段——prepare（串行闸门：
// 查找/确认/守卫/中断检查）→ run（唯一并发段：handler 调用）→
// finalize（提交游标内：归一化/显示/统计/事件）。调度循环拆至
// CLFToolScheduler（持有本类引用）。execute 保留为串行兼容壳
// （maxParallel=1 调度——既有调用点/串行等价回归零行为变化）。
//
// 批次接口 beginBatch/finishBatch：进度 guard + summary + 统计写回。
// 单线程批次假设：同一时刻至多一个批次在跑（AgentLoop 单线程驱动
// schedule）——批次状态用成员承载，注释钉死不变量。
//
// example:
//   CLFToolExecutor executor(tools, securityPolicy, confirmCb);
//   auto results = executor.execute(toolCalls);           // 兼容壳（串行）
//   // 或由调度器驱动（分册 3 主体）：
//   CLFToolScheduler scheduler(executor, maxParallel);
//   auto r = scheduler.schedule(toolCalls);

#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "CLFTypes/CLFTypes.hpp"
#include "CLFTypes/CLFToolFacts.hpp"   // UI facts 前置声明（emitToolFinished 尾参）
#include "CLFTypes/ICLFOutput.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"

namespace CLF::CLFPluginApi { class ICLFFileService; }
namespace CLF::CLFTypes {
class ICLFContentOutput;
class ICLFProgressOutput;
class CLFEventBus;
}
namespace CLF::CLFCore {

class CLFComputerUseManager;
class CLFComputerUseAttempt;
class CLFConsentManager;

struct ToolStats;
class CLFToolScheduler;

class CLFToolExecutor {
public:
    // C3：依赖窄化——5 方法跨内容+进度两通道，收两窄指针替代宽 ICLFOutput
    CLFToolExecutor(std::vector<CLFTool>& tools,
                    CLFSecurityPolicy& policy,
                    std::function<bool(const std::string&)> confirmCallback,
                    ToolStats& stats,
                    CLF::CLFPluginApi::ICLFFileService* fileService,
                    CLF::CLFTypes::ICLFContentOutput* contentOutput = nullptr,
                    CLF::CLFTypes::ICLFProgressOutput* progressOutput = nullptr,
                    std::atomic<bool>* interruptFlag = nullptr,
                    const CLFTimerLabels* labels = nullptr,
                    std::atomic<int>* thinkingSec = nullptr,
                    // 事件化重构步骤 2：非空时发射 ToolStarted/ToolFinished
                    // （双轨——直调保留；nullptr = 不发射，既有调用点零改动）
                    CLF::CLFTypes::CLFEventBus* eventBus = nullptr,
                    // 多模态 v2.4 §4.3：图片输入能力门禁（会话开关 && 模型视觉）。
                    // 默认空 = 恒不允许（fail-closed，旧调用点零破坏）。并发段调用，
                    // 传入者须保证线程安全（AgentLoop 读 atomic + 只读配置）。
                    std::function<bool()> imageInputAllowed = {},
                    CLFComputerUseManager* cuaManager = nullptr,
                    std::function<void(std::shared_ptr<CLFComputerUseAttempt>)> cuaAttemptObserver = {},
                    CLFConsentManager* consentManager = nullptr,
                    // UI 视图身份（设计 v1.2 §13.3）：ToolStarted/ToolFinished/
                    // DiffPreview 事件须带本回合 turnId（新增尾参默认空=旧调用兼容）。
                    std::string currentTurnId = {});
    ~CLFToolExecutor();   // cpp 定义（unique_ptr<BatchProgressGuard> 需完整类型）
    CLFToolExecutor(CLFToolExecutor&&) = default;   // 引用成员可移（= 引用拷贝）；
                                                    // 拷贝构造保持删除（不可拷贝）

    // ==================== 单工具三段（调度器驱动，分册 3 §3.1） ====================

    // prepare 产物——run/finalize 共享的执行上下文。
    // toolIndex = m_tools 下标（prepare 定位后固定；dispatch 期间注册表
    // 结构稳定——插件热卸载语义为 handler 兜底，不缩容）。
    // Write 预览摘要：TOCTOU/渲染在 prepare 完成，finalize 仅需 diff 行
    // 显示所需标量（WritePreview 结构保持 cpp 内部）。
    struct PreparedCall {
        size_t toolIndex = 0;
        std::string keyParam;
        bool useProgressive = false;
        bool isWriteTool = false;
        std::string previewFilePath;
        // 写操作事实（设计 §13.1）：create=目标原不存在的新建；update=已存在文件写入/编辑。
        // 仅写工具 prepare 成功时非空；供 ToolFinished outcome meta 使用。
        std::string previewOperation;
        // prepare 阶段产生的 typed 警告（危险命令/POST 副作用）；finalize 带进
        // ToolFinished.m_toolOutcome.m_warnings，完成后仍可被 rich 视图显示。
        std::vector<CLF::CLFTypes::CLFToolWarning> warnings;
        bool previewHasDiffLines = false;
        bool previewDiffTruncated = false;
        int  previewAdded = 0;
        int  previewRemoved = 0;
        int  previewHunks = 0;
        // 分册 4：diff 渲染行列表（buildDiffLines 的截断后最终条目；
        // second = ICLFOutput::LineStyle 枚举序）——DiffPreview 事件 payload
        std::vector<std::pair<std::string, int>> previewDiffLines;
        // UI 大 diff 折叠/详情用：同一 buildDiffLines 的未做32行显示裁剪版本。
        // 旧 previewDiffLines 的 legacy 32行上限保持不变。
        std::vector<std::pair<std::string, int>> previewFullDiffLines;
        // C-high：ComputerUse 风险工具走专用 gate（绕过旧安全模式 fail-closed）；
        // 参数/确认/状态映射由 Manager 负责。
        bool isCuaTool = false;
        // C-high 输入工具：prepare 期已确认、已 Close 观察的一次性 Attempt；run 期执行/可取消。
        std::shared_ptr<CLFComputerUseAttempt> m_cuaAttempt;
    };

    // prepare 结果三态：
    //   Ready    —— 闸门通过，可 dispatch（run）
    //   Fallback —— 合成失败结果（not_found/blocked/denied/预览失败等），
    //               不 dispatch，照常走提交（finalize 发 ToolFinished）
    //   Aborted  —— 中断，调度器停止补充并为剩余补"未执行"结果
    struct PrepareOutcome {
        enum class Kind { Ready, Fallback, Aborted };
        Kind kind = Kind::Ready;
        CLFToolResult fallback;   // Fallback 时的合成结果
        std::string errorKind;    // Fallback 时 ToolFinished 的 errorKind
        // 分册 4：✗ 行全文（含 "  ⎿ ✗ " 前缀与换行——unknown/blocked/denied/
        // 预览失败 errorMsg/File too large/File modified）——errorKind 不足以
        // 区分行文案，core 拼好经 ToolFinished.m_displayError 传适配器直显
        std::string displayError;
        // 分册 4：⚠ 提示行全文（危险命令/POST 升级——prepare 中段显示，
        // 成功/denied 路径都要显示；空 = 无警告）
        std::string warningText;
    };

    // run 产物：handler 原始结果 + 失败判定（formatToolResult 纯函数在
    // run 内判定——settle 时失败信号即可见，调度器 fail-fast 停止派发
    // （dsh §8 语义）；finalize 复用不再重判。run 并发段零 UI/事件/统计）
    struct RunOutcome {
        CLFToolResult result;
        bool exceptionCaught = false;
        std::string displayError;   // 异常时的截断展示文本（100 字符内）
        bool ok = true;             // formatToolResult 判定（false = handler 失败/异常）
        std::string resultText;     // 展示文本（formatToolResult 或 displayError）
        int resultLines = 0;        // ✓ 行显示用（成功大结果 "N lines, M chars"）
        int resultChars = 0;
        long long durationMs = -1;  // UI facts：handler 实际执行耗时（单调 ms；-1 未测/fallback）
    };

    // finalize 产物：提交结果 + ok（false = handler 失败/异常——调度器
    // 失败静默信号 §3.6；Fallback 恒 true 不触发静默）
    struct FinalizeOutcome {
        CLFToolResult result;
        bool ok = true;
    };

    PrepareOutcome prepare(const CLFToolCall& call, PreparedCall& pc);
    RunOutcome run(const CLFToolCall& call, const PreparedCall& pc);
    // 分册 4：displayError/warningText 自 prepare 产物（调度器 slot 转存）
    FinalizeOutcome finalize(const CLFToolCall& call, const PreparedCall& pc,
                             RunOutcome&& raw, bool isFallback,
                             const std::string& errorKind,
                             const std::string& displayError,
                             const std::string& warningText);

    // ==================== 批次接口（schedule 驱动） ====================
    // beginBatch：进度 guard 激活 + 统计快照（m_stats 会话累计为基底）
    void beginBatch();
    // finishBatch：summary 提交 + m_stats 写回（中断/失败路径同样调用——
    // 与现状"break 后仍提交 summary"语义一致）
    void finishBatch(int totalCalls);

    // ==================== 调度器支撑 ====================
    bool isInterrupted() const { return m_interruptFlag && m_interruptFlag->load(); }
    // 工具查找（调度器分类用）；返回指针仅限调用方即时消费（不存）
    const CLFTool* findTool(const std::string& name) const;
    // EX-08 隐私：computer_ 前缀工具的 ToolStarted/keyParam 绝不回退原文；只输出安全 action/token。
    static std::string safeComputerUseKeyParam(const std::string& toolName, const std::string& arguments);
    // EX-07：CUA 结果信封语义分类（error/partial/uncertain/cancelled 非成功；
    // dispatched_unverified 属可继续但必须提示待重新截图核实）。
    struct CuaResultView {
        bool semanticOk = true;
        bool needsReverify = false;
        std::string status;
        std::string errorCode;
    };
    static CuaResultView classifyComputerUseResult(const std::string& resultJson);

    // 兼容壳：串行调度（maxParallel=1——零行为变化承诺；第三批 AgentLoop
    // 切轨 CLFToolScheduler 后，此壳仅剩串行等价回归用途）
    std::vector<CLFToolResult> execute(const std::vector<CLFToolCall>& calls);

private:
    // 批次进度 guard：commit(summary) 正常提交；析构兜底 finishProgress("")
    // （schedule 异常逃逸路径——与现状 ProgressGuard 同语义）
    struct BatchProgressGuard {
        CLF::CLFTypes::ICLFProgressOutput* out;
        bool committed = false;
        explicit BatchProgressGuard(CLF::CLFTypes::ICLFProgressOutput* o)
            : out(o) {}
        ~BatchProgressGuard() { if (!committed && out) out->finishProgress(""); }
        void commit(const std::string& s) { committed = true; if (out) out->finishProgress(s); }
    };

    void emitToolFinished(const CLFToolResult& r, bool ok,
                          const std::string& errorKind,
                          const std::string& displayResult,
                          const std::string& displayError,
                          const std::string& warningText,
                          const std::string& arguments,
                          const CLF::CLFTypes::CLFToolOutcomeMeta* outcomeMeta = nullptr,
                          const CLF::CLFTypes::CLFToolInvocationMeta* invocationMeta = nullptr);
    // 分册 4：ToolStarted 事件发射（prepare 内——header 条件 core 算好）
    void emitToolStarted(const CLFToolCall& call, const std::string& keyParam,
                         bool showHeader);
    // 分册 4：DiffPreview 事件发射（prepare Write 路径——renderDiff 直调移除后）
    void emitDiffPreview(const PreparedCall& pc);

    std::vector<CLFTool>& m_tools;
    CLFSecurityPolicy& m_securityPolicy;
    std::function<bool(const std::string&)> m_confirmCallback;
    ToolStats& m_stats;
    CLF::CLFTypes::ICLFContentOutput*  m_contentOutput = nullptr;   // C3 窄指针
    CLF::CLFTypes::ICLFProgressOutput* m_progressOutput = nullptr;  // C3 窄指针
    std::atomic<bool>* m_interruptFlag;
    const CLFTimerLabels* m_labels = nullptr;
    std::atomic<int>* m_thinkingSec = nullptr;
    CLF::CLFPluginApi::ICLFFileService* m_fileService = nullptr;
    CLF::CLFTypes::CLFEventBus* m_eventBus = nullptr;   // 步骤 2 双轨发射
    std::function<bool()> m_imageInputAllowed;          // 多模态图片输入门禁（默认空=不允许）
    CLFComputerUseManager* m_cuaManager = nullptr;      // 非拥有；nullptr=未装配 CUA
    std::function<void(std::shared_ptr<CLFComputerUseAttempt>)> m_cuaAttemptObserver;
    CLFConsentManager* m_consentManager = nullptr;      // 非拥有；生产经 AgentLoop 会话授权模块
    std::string m_currentTurnId;                        // 事件 turnId（UI 视图块身份；空=旧调用）

    // ---- 批次状态（beginBatch 重置；单线程批次假设——§3.4 提交游标/
    // 串行闸门内执行，天然串行安全）----
    std::unique_ptr<BatchProgressGuard> m_batchGuard;
    int m_batchSearchCount = 0;      // 会话累计快照基底
    int m_batchReadCount = 0;
    int m_batchProgressReads = 0;    // 批次内读类计数（summary）
    int m_batchProgressEdits = 0;    // 批次内写类计数
    std::vector<std::string> m_batchDetailLines;   // 详情行（summary 附加）
};

} // namespace CLF::CLFCore
