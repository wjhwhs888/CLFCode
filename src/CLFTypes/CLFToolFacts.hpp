// CLFToolFacts.hpp — 工具调用/结果的纯领域事实类型（设计-UI界面信息显示优化 v1.2 §13.1/§13.4）
//
// 归属 clf_types：后端（ToolExecutor/AgentLoop）产出事实，clf_view 只做显示归一；
// 不依赖 FTXUI/ANSI/视图文案。所有字段只追加，默认值=旧行为/事实缺失。
//
// 约束：
//   - m_outcome 由后端判定，UI 不得从退出码/工具名猜；白名单 grep/rg/findstr/diff/fc
//     的 exit 1 若后端判 Success，则必须 m_outcome=Success 且带 m_processExitCode=1。
//   - 无进程（权限/校验/未知工具/超时/取消）m_processExitCode 保持 nullopt，不造退出码。
//   - CUA 脱敏：m_detailAllowed=false 时正文/原始参数/截图文字绝不进详情或复制；
//     m_cuaStatus 仅保留原始 CUA 语义状态（ok/captured/dispatched_unverified/partial/
//     uncertain/cancelled/error），由 clf_view 独立映射，不与普通 failureKind 合并。
//   - m_factsComplete=false 或字段缺失=统计/明细不完整，projector 不补造精确计数。

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CLF::CLFTypes {

// 工具结果总体语义（§13.1）。Success→✓；Failure→✗；Cancelled→⏹；
// Uncertain→?；DispatchedUnverified→↗「已派发·未验证」；Partial→◐「部分完成」。
enum class CLFToolOutcome : std::uint8_t {
    Success = 0,
    Failure,
    Cancelled,
    Uncertain,
    DispatchedUnverified,
    Partial
};

// Failure 的细分类别；Success/Cancelled/... 时为 None 或不适用。
enum class CLFToolFailureKind : std::uint8_t {
    None = 0,
    ProcessExit,
    ToolError,
    Timeout,
    Cancelled,
    PermissionDenied,
    Validation,
    SpawnFailed,
    Unknown
};

// 回合内错误/重试文案分类（§13.4）：只由后端判定，不靠 projector 匹配文本。
// None = 旧事件/未分类（新 projector 不据此造瞬态/最终失败块）。
enum class CLFNoticeClass : std::uint8_t {
    None = 0,
    TransientStatus,
    FinalError,
    HistoryNotice
};

// todo_write成功结果的结构化清单项（§3.2/13.5详情审计）：来自后端规范化结果，
// 非解析模型自然语言；详情显示用，不改变待办业务状态/持久化格式。
struct CLFTodoFactItem {
    std::string m_content;
    std::string m_status;   // pending / in_progress / completed（后端已规范化）
};

struct CLFToolWarning {
    std::string m_code;      // 稳定类别码（后端给出；如危险命令/远端副作用）
    std::string m_text;      // 已净化可显示文本（仅数据；projector 再安全净化）
    bool m_needsConfirm = false;
};

// ToolStarted/ToolFinished 的安全调用元数据（§13.1）：projector 只消费此视图，
// 不直接把原始 m_arguments 广播给新视图。
struct CLFToolInvocationMeta {
    std::string m_safeName;      // 工具名
    std::string m_safeTarget;    // 安全目标摘要（路径/命令首行/pattern/等，已截断）
    bool m_redacted = false;     // 参数含敏感内容、已脱敏
    bool m_detailAllowed = true; // CUA computer_* 为 false：详情/verbose/复制永不显示原始输入
    std::string m_safeInput;     // 可安全显示给详情/verbose 的输入文本；空=无/禁止
};

// ToolFinished 的结构化结果事实（§13.1 核心字段；工具专属统计后续只追加）。
struct CLFToolOutcomeMeta {
    CLFToolOutcome m_outcome = CLFToolOutcome::Success;
    CLFToolFailureKind m_failureKind = CLFToolFailureKind::None;

    std::string m_cuaStatus;                  // 仅 CUA：ok/captured/dispatched_unverified/partial/uncertain/cancelled/error
    std::optional<int> m_processExitCode;     // 仅真实进程退出码；无进程=nullopt
    long long m_durationMs = -1;              // 实际 handler 执行耗时（单调 ms，不含确认/排队）；-1=未知
    bool m_factsComplete = false;             // false=统计/明细不完整（不显示精确计数/耗时推断）

    bool m_blocked = false;                   // 被安全/确认/策略阻止
    bool m_notExecuted = false;               // 未执行 handler（fallback/拒绝/预览失败）
    std::string m_errorCode;                  // 稳定错误码（可空）
    std::string m_reason;                     // 可显示的失败/原因文本（后端给出；可为空）
    std::vector<CLFToolWarning> m_warnings;   // typed 安全/副作用提示

    std::string m_operation;                  // 写操作事实：create/update/delete/binary（空=非写）
    std::string m_path;                       // 写操作目标路径

    // —— execute_command 专属（§13.1；字段不存在/不适用保持 -1/空）——
    std::string m_stdout;                     // 原始 stdout 事实（与 stderr 分开；详情/内联由 projector 定）
    std::string m_stderr;                     // 原始 stderr 事实
    int m_stdoutLineCount = -1;               // CRLF/CR 归一 LF 后的非空行数；-1=未知
    int m_stderrLineCount = -1;

    // —— read_file 专属（§13.1；缺失/未知保持 0/-1/false，不补造）——
    int m_readStartLine = 0;                  // 实际返回起始行（1-based；0=无范围/未知）
    int m_readEndLine = 0;                    // 实际返回结束行（含端点）
    int m_readReturnedLineCount = -1;         // 实际返回行数；-1=未知
    int m_readTotalLineCount = -1;            // 文件总行数（仅可靠时给出）；-1=未知
    long long m_readSizeBytes = -1;           // 文件字节大小；-1=未知
    bool m_readTruncated = false;             // 返回内容只是文件的一部分
    bool m_readContentKnown = false;          // 成功文本读取已解析到 m_readContent（空文件也 true）
    std::string m_readContent;                // 原始已返回正文（未再解析；详情展示时净化/受预算）

    // —— search_content 专属（§13.1；后端权威统计，缺失/无效保持-1/false）——
    int m_searchMatchedLineCount = -1;        // 有效命中行累计（含head/tail折叠中间行）；-1未知
    int m_searchMatchedFileCount = -1;        // 去重命中文件数；-1未知
    bool m_searchCountsComplete = false;      // true=无500截断/中断/跳过大文件的精确全集
    bool m_searchContentKnown = false;        // 已解析handler.content原文（供Ctrl+O明文详情，非raw JSON）
    std::string m_searchContent;              // handler已返回的命中文本/提示（未再解析；显示时净化/预算）

    // —— todo_write 专属（成功规范化结果；详情人类可读清单用）——
    bool m_todoKnown = false;                 // 成功解析到todos数组（含空清单）
    int m_todoTotalCount = -1;                // 后端返回清单总数（不必等于m_todoItems条数）
    std::vector<CLFTodoFactItem> m_todoItems; // 详情保留前50条；超出用totalCount提示另有N项

    // —— list_directory 专属（§13.1；成功解析到 handler 返回内容时填充；否则 -1/false）——
    int m_listEntryCount = -1;                // 后端实际返回条目数（文件+目录按返回行）；-1未知
    bool m_listTruncated = false;             // handler 声明结果不完整（若未来提供 truncated）
    bool m_listCountsComplete = false;        // 已成功解析后端返回的完整条目清单
    bool m_listContentKnown = false;          // 已解析handler.content原文（Ctrl+O按行明文展示）
    std::string m_listContent;                // handler已返回目录文本（显示时净化/预算）

    // —— 写操作 diff 事实（write_file/edit_file；成功且有预览时填充；否则 -1/空/false）——
    // 仅复制后端已生成的安全预览行（已脱敏/截断）；不在此解析原始文件内容。
    int m_diffAdded = -1;                     // 新增行数；-1=未知/不适用
    int m_diffRemoved = -1;                   // 删除行数；-1=未知/不适用
    int m_diffHunks = -1;                     // hunk 数；-1=未知/不适用
    bool m_diffTruncated = false;             // 后端预览/diff 已截断（不显示精确完整摘要）
    std::vector<std::string> m_diffLines;     // 后端预览文本行（含摘要行，无 ANSI 码；已净化前）
    std::vector<int> m_diffLineStyles;        // 与 m_diffLines 对齐的后端预览样式：0普通/1Added/2Removed/3Context

    // —— web_fetch 专属（成功响应时填充；失败/未知保持 -1/0/false，不造状态）——
    int m_webHttpStatus = -1;                 // 最终/响应 HTTP 状态码；-1 未知
    long long m_webBodyBytes = -1;            // 已接收 body 字节数（截断后实际大小）；-1 未知
    bool m_webTruncated = false;              // web_fetch 结果标记 truncated
    bool m_webBinary = false;                 // web_fetch 结果标记 binary
    bool m_webResponseKnown = false;          // 已解析到 body（成功响应；空 body 也 true）
    std::string m_webBody;                    // 实际已接收 body 文本（未再解析；详情展示时净化/受预算）

    // —— 写操作 diff 大预览事实（在既有 m_diffLines 32行显示裁剪之外另存）——
    // 后端 buildDiffLines 的未做32行显示裁剪版本（含摘要/hunk/上下文/行号文本，
    // 仍受 CLFDiff 200渲染行/3000源行/500KB 上限）。仅成功且预览非截断、样式对齐时
    // 供 Projector 认证并用于大 diff 折叠/更完整详情；缺失/不齐一律回退旧预览，不猜。
    std::vector<std::string> m_diffFullLines;
    std::vector<int> m_diffFullLineStyles;

    // —— run_command_background 专属（仅成功解析 handler 的启动结果 JSON）——
    bool m_bgLaunchKnown = false;             // 已解析到 success=true 的启动结果
    std::string m_bgTaskId;                   // 后台任务 id（如 job-...）
    std::string m_bgContent;                  // handler 给的已启动可读文本；详情展示时净化
};

} // namespace CLF::CLFTypes
