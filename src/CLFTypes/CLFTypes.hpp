// CLFTypes.hpp — 项目共享纯数据类型定义
// 零项目头依赖（仅标准库），所有模块安全包含
//
// 从 CLFAgentLoop.hpp / CLFContext.hpp / CLFSecurityPolicy.hpp 提取，
// 消除 CLFConfigLoader→CLFAgentLoop、CLFProtocolAdapter→CLFAgentLoop 的重型头依赖

#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "CLFTypes/CLFUiConfig.hpp"

namespace CLF::CLFCore {

// ============================================================================
// 安全策略相关枚举
// ============================================================================

enum class CLFSecurityMode {
    Auto    = 0,  // L1 自动：全放行
    Analyze = 1,  // L2 分析：读放行，写/命令阻断
    Edit    = 2,  // L3 编辑：读放行，写/命令需确认
    Manual  = 3   // L4 手动：读放行，写/命令需确认
};

enum class CLFToolRisk {
    Read    = 0,  // 读操作：永不限制
    Write   = 1,  // 写操作（文件覆盖等）
    Command = 2,  // 命令执行（不可控副作用）
    ComputerUse = 3 // CUA 专用：仅允许 CUA Gate 分支处理（旧策略 fail-closed）
};

// ============================================================================
// 消息与工具调用数据结构
// ============================================================================

struct CLFToolCall {
    std::string m_id;
    std::string m_name;
    std::string m_arguments; // JSON string
};

// 产品 CUA 截图的宿主内存 transient 标签（v2.4 §4.11）：
// 默认零；不写 JSONL/event_log/wire/日志/展示，不参与持久字段比较。
// 普通拷贝保留，用于把最终请求实际保留的截图绑定回 Manager 的 Captured 观察。
struct CLFCuaCaptureTag {
    std::uint64_t m_generation = 0;
    std::uint64_t m_captureSeq = 0;
};

// 图片附件元信息（v2.4 §3.1）：路径引用策略，不持有 base64。
struct CLFImageRef {
    std::string    m_path;        // UTF-8 路径
    std::string    m_mimeType;    // image/png / image/jpeg / image/gif / image/webp
    std::uintmax_t m_sizeBytes = 0;
    std::string    m_source;      // 宿主可信赋值："tool:read_file" | "tool:computer_screenshot"
    CLFCuaCaptureTag m_cuaCaptureTag{};  // transient，不序列化
};

struct CLFToolResult {
    std::string m_toolCallId;
    std::string m_name;      // 工具名
    std::string m_content;
    // A5-concludesTurn：true = 本工具执行后回合应结束（工具静态声明，仅成功路径置位）
    bool        m_concludesTurn = false;
    // 多模态（v2.4）：工具结果附图引用（末尾追加，默认空=旧行为不变）
    std::vector<CLFImageRef> m_images;
};

struct CLFMessage {
    std::string m_role;     // "system" | "user" | "assistant" | "tool"
    std::string m_content;  // 文本内容（assistant 发出 tool_calls 时可为空）
    std::vector<CLFToolCall> m_toolCalls; // assistant role: 请求的工具调用
    std::string m_toolCallId;             // tool role: 对应的 tool_call_id
    std::string m_name;                   // tool role: 函数名
    // 多模态（v2.4）：消息附图引用（末尾追加，默认空=旧行为不变）
    std::vector<CLFImageRef> m_images;
    // subagent（S0，末尾追加）：合成通知来源标记。仅 user 通知消息非空；
    // 请求序列化忽略，turn 行 JSON 按需持久化（空 = 老文件/普通消息）。
    std::string m_subtype;  // "" | "subagent-notice"
    std::string m_taskId;   // notice 对应的子任务 id（"sub-xxxxxxxx"）
};

// subagent 合成通知（S0）：与 CLFTodoItem 同层，taskId 用于 resume 对账。
struct CLFSubagentNotice {
    std::string m_taskId;   // "sub-3f7a1c09"
    std::string m_text;     // 通知全文（已按 subagent_result_max_chars 截断）
};

// B 后台 shell 完成通知（S0 的 CLFSubagentNotice 语义不变；type 末尾追加）
struct CLFBackgroundJobNotice {
    std::string m_taskId;   // "job-3f7a1c09"
    std::string m_text;     // 注入模型的完整通知文本
};

// ============================================================================
// 工具调用统计
// ============================================================================

struct ToolStats {
    int searchCount = 0;
    int readCount   = 0;
    int totalCalls  = 0;
    int totalTokens = 0;  // P2-4/R4: 会话累计 token（0 = 未统计，不估猜）
    int turnTokens  = 0;  // 2026-09-20: 本轮（当前回合）累计 token——回合开头
                          // 快照清零，展示"本轮实际使用"（与累计同字段缺失规则）
};

// ============================================================================
// Agent 配置
// ============================================================================

struct CLFAgentConfig {
    // —— connection（连接认证）——
    std::string m_apiBaseUrl = "https://api.deepseek.com";
    std::string m_apiKey;

    // —— chat_completions（对齐 DeepSeek API 参数）——
    std::string m_modelName    = "deepseek-v4-flash";
    std::string m_subModel     = "deepseek-v4-pro";
    int         m_maxTokens    = 8192;
    float       m_temperature  = 0.0f;
    float       m_topP         = 1.0f;
    float       m_frequencyPenalty = 0.0f;
    float       m_presencePenalty  = 0.0f;
    std::string m_responseFormat   = "text";
    std::vector<std::string> m_stop;
    bool        m_stream       = false;
    std::string m_thinkingLevel = "max";

    // —— agent（Agent 行为参数）——
    int         m_maxContextWindow      = 1048576;
    // A5：默认 48（原 16）——触顶语义改造后上限定义"阶段粒度"而非"任务容量"，
    // 触顶是阶段完成点不是失败（设计-工具调用循环上限机制改造 §3.2）
    int         m_maxToolCallIterations = 48;
    // 并行工具调用上限（事件化重构分册 3，dsh §10）：默认 10；1 = 完全串行
    // （安全阀——串行 = 现行为）；校验 ≥1
    int         m_maxParallelToolCalls = 10;
    bool        m_contextCompression    = false;
    // S3-1: 自动摘要触发阈值（剩余窗口 < 阈值时触发，受 m_contextCompression 开关控制）
    int         m_autoSummaryThreshold  = 4000;
    // S3-2: 按模型名的 max_tokens 覆盖表（模型名 → 上限；未命中用全局 m_maxTokens。
    // 不内置猜值——由用户配置文件显式声明，程序零瞎猜）
    std::map<std::string, int> m_modelMaxTokens;
    int         m_maxResponseDelaySec   = 300;
    // 命令执行超时（2026-09-23 命令执行层 §10.2 用户拍板）：默认 120s
    // （对齐 Claude Code Bash 2 分钟默认）；上限 = 配置项——有效超时 =
    // min(模型请求值, 上限) 在 handler 层做，执行器硬顶 3600 兜底。
    // 与 m_maxResponseDelaySec 是不同故障域（一个管"等模型响应"，一个管"跑命令"）
    int         m_commandDefaultTimeoutSec = 120;
    int         m_commandMaxTimeoutSec     = 600;
    std::string m_interactionLanguage   = "zh-CN";
    // 默认 auto（全放行）——2026-10-14 用户定调；运行时 /mode 或配置文件可改
    std::string m_securityMode          = "auto";
    // S2-1: 允许 read_file 读取工作区之外的绝对路径（默认关闭，逃生口）
    bool        m_allowAbsoluteRead     = false;
    // S2-2: 危险命令检测的前缀白名单（命中则跳过检测），默认空
    std::vector<std::string> m_commandAllowlist;

    // —— 多模态（v2.4 §3.3/§4.9）——
    bool        m_imageInput = false;              // agent.image_input：会话初始开关
    std::vector<std::string> m_visionModels;       // agent.vision_models：支持视觉的模型名
    int         m_imageHistoryRounds = 3;          // agent.image_history_rounds

    // —— CUA 电脑自动操作（设计 v1.1 §八）——
    bool        m_computerUseEnabled = false;      // computer_use.enabled：默认关闭，仅解锁能力

    // —— logging（日志配置）——
    std::string m_logLevel   = "info";
    std::string m_logFile    = "clf_agent.log";
    bool        m_logConsole = false;

    // —— B 后台 shell（设计-共享异步任务底座与后台 shell §七；末尾追加）——
    int  m_backgroundCommandMaxActive      = 4;       // clamp [1,16]
    bool m_backgroundCommandAutoWake       = true;
    int  m_backgroundCommandMaxRuntimeSec  = 0;       // 0=不自动超时；1..3600
    int  m_backgroundCommandMaxOutputBytes = 262144;  // 每流上限；clamp [4KiB,1MiB]
    int  m_backgroundCommandResultMaxChars = 4000;    // 通知正文上限

    // —— subagent S1（设计 v3 §3.5；末尾追加；S7 再接 ConfigLoader/模板）——
    int  m_subagentMaxActive = 2;            // 同时存活上限（1-4 钳制）
    int  m_subagentMaxDepth = 1;             // 1 = 禁止孙代理
    bool m_subagentAutoWake = true;
    int  m_subagentResultMaxChars = 4000;    // 结果截断 UTF-8 安全 头60%+尾40%

    // —— UI 显示（设计-UI界面信息显示优化 v1.2 §6.2/§13.7；末尾追加）——
    CLFUiConfig m_ui;
};

// ============================================================================
// 工具定义
// ============================================================================

struct CLFTool {
    std::string m_name;
    std::string m_description;
    std::string m_parametersSchema; // JSON Schema 字符串
    CLFToolRisk m_risk = CLFToolRisk::Read;
    // A5-concludesTurn：注册时静态声明"本工具执行成功后回合应结束"（当前零工具声明，机制先行）
    bool m_concludesTurn = false;
    // B1 能力标签（2026-09-03，设计-阶段1 §五 B1）：替代 executor 名字匹配的统计分类。
    // 口径定案（B1-4）：read 桶 = {read_file, list_directory}；search 桶 = {search_content}；
    // web_fetch 不进统计桶（现状）；忘打标 → 仅统计缺失（低危，B1-5 定案无需注册强校验）。
    // 写/命令分类不经标签——m_risk（Write/Command）即能力声明（B1 设计简化）
    bool m_isSearch = false;  // 计入 searchCount 桶
    bool m_isRead   = false;  // 计入 readCount/progressReads 桶
    std::function<std::string(const std::string&)> m_handler; // 参数为 JSON string
    // 并发安全判定（事件化重构分册 3，dsh §2）：nullptr = 独占（fail-closed
    // 默认——所有现工具初始全部独占，声明一个放开一个）；接收参数 JSON
    // 原文，返回严格 true 才允许并行。约束（dsh §16.2）：判定内不抛异常
    // 表达"不安全"——直接返回 false。纯调度元数据，不进工具描述/schema
    // （不泄漏给模型——dsh §2.3）
    std::function<bool(const std::string& argsJson)> m_isConcurrencySafe;
};

// ============================================================================
// 会话摘要（/exit 时生成，/resume 时注入为 system 消息）
// ============================================================================

// 待办项（S2-6）
// 刻意不独立落盘：对标 dsh（todo 是会话事件）与 Claude Code（按会话分片存），
// 二者都不往用户工作目录写元数据。此处随会话一起持久化。
// 状态取值对齐 dsh：pending / in_progress / completed
struct CLFTodoItem {
    std::string m_id;
    std::string m_content;
    std::string m_status = "pending";
};

// B4（2026-09-03）：会话恢复回显结构化行——restoreSession 解析产出，
// UI 层（cmdResume）渲染折叠块；core 不再拼 UI 文案（P0-6 关闭）
struct CLFSessionEchoLine {
    enum class Kind { User, Assistant, TodoRound, TodoComplete };
    Kind m_kind;
    std::string m_content;              // User/Assistant 行文本（其余为空）
    std::vector<CLFTodoItem> m_todos;   // TodoRound/TodoComplete 清单
};

struct CLFSessionSummary {
    std::string              m_summary;        // 总体摘要文本
    std::string              m_currentPlan;    // 当前计划/任务描述
    std::vector<std::string> m_keyDecisions;   // 关键决策列表
    std::vector<std::string> m_filesModified;  // 涉及的文件路径
    std::vector<std::string> m_pendingTasks;   // 待完成任务
    std::string              m_method;         // "api" | "rule_based"
    bool                     m_valid = false;

    bool isEmpty() const { return !m_valid || m_summary.empty(); }

    // 转换为注入上下文的 system 消息体
    std::string toSystemMessage() const {
        std::string msg = "[会话摘要";
        if (m_method == "api") msg += " — API 生成";
        msg += "]\n\n";
        msg += "## 摘要\n" + m_summary + "\n";
        if (!m_keyDecisions.empty()) {
            msg += "\n## 关键决策\n";
            for (const auto& d : m_keyDecisions) msg += "- " + d + "\n";
        }
        if (!m_currentPlan.empty()) {
            msg += "\n## 当前进度\n" + m_currentPlan + "\n";
        }
        if (!m_filesModified.empty()) {
            msg += "\n## 涉及文件\n";
            for (const auto& f : m_filesModified) msg += "- `" + f + "`\n";
        }
        if (!m_pendingTasks.empty()) {
            msg += "\n## 待完成\n";
            for (const auto& t : m_pendingTasks) msg += "- [ ] " + t + "\n";
        }
        return msg;
    }
};

// ============================================================================
// 计时器标签配置
// ============================================================================

struct CLFTimerLabels {
    std::string thinking = "thinking";
    std::string thought   = "thought";
    std::string working   = "Working";
    std::string worked    = "Worked";
};

// 格式化耗时（秒 → "1m55s" / "38s"）
inline std::string formatDurationSeconds(long long sec) {
    if (sec >= 60)
        return std::to_string(sec / 60) + "m" + std::to_string(sec % 60) + "s";
    return std::to_string(sec) + "s";
}

// UI 侧 head/tail 截断（dsh 模式）：前 n 条 + marker + 后 n 条
// 条目数 <= 2n 时原样返回；按"条"操作，天然不劈半多字节字符
template <typename T>
std::vector<T> headTailCapWithMarker(const std::vector<T>& items,
                                     const T& marker, size_t n = 16) {
    if (items.size() <= n * 2) return items;
    std::vector<T> out;
    out.reserve(n * 2 + 1);
    out.insert(out.end(), items.begin(), items.begin() + n);
    out.push_back(marker);
    out.insert(out.end(), items.end() - n, items.end());
    return out;
}

// ============================================================================
// 本地时间戳（P2-3，双平台——顺带覆盖整体审查 P2-8 的平台分支）
// ============================================================================

// 日期戳 "YYYY-MM-DD"（跨日判定用）
inline std::string localDateStamp() {
    std::time_t t = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
             lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    return buf;
}

// token 数格式化（P2-4 summary 用）：<1000 原样，否则 "X.Xk"
inline std::string formatTokenCount(long long n) {
    if (n < 1000) return std::to_string(n);
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1fk", n / 1000.0);
    return buf;
}

// 时间戳：withDate=false → "HH:mm"；withDate=true → "MM-DD HH:mm"
inline std::string localTimeStamp(bool withDate = false) {
    std::time_t t = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now());
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    char buf[32];
    if (withDate) {
        snprintf(buf, sizeof(buf), "%02d-%02d %02d:%02d",
                 lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    } else {
        snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    }
    return buf;
}

} // namespace CLF::CLFCore
