// CLFMessageCodec.hpp — 消息 JSON 编解码器
// 合并 CLFContext::serialize/restore 与 CLFSessionManager 的 JSON 序列化重复
// 统一的消息 ↔ JSON 双向转换
//
// example:
//   std::string json = CLFMessageCodec::serialize(messages);
//   auto messages = CLFMessageCodec::parse(jsonStr);

#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

#include "CLFTypes/CLFTypes.hpp"

namespace CLF::CLFCore {

// B4/P1-7（2026-09-03）：jsonl 行类型常量单点——原字面量分散 3 文件 ≥12 处
// （MessageCodec 序列化/解析校验、SessionManager loadJsonl 分发、AgentLoop 回显）。
// 新增行类型 = 此处加常量 + 解析注册（未知类型静默跳过安全网保留）
namespace JsonlType {
inline constexpr const char* kHeader       = "header";
inline constexpr const char* kTurn         = "turn";
inline constexpr const char* kTodoSnapshot = "todo_snapshot";
inline constexpr const char* kComplete     = "complete";
inline constexpr const char* kSummary      = "summary";
// 事件化重构分册 2（2026-10-13）：工具调用/结果事件明细——一行一工具，
// 回合末随 turn 落盘，恢复时完整重建"当时执行了什么"（用户痛点根治）。
// 老文件无此行 = 兼容跳过（既有"未知类型静默跳过"安全网）
inline constexpr const char* kEventLog     = "event_log";
// B 后台 shell：父会话文件的启动/终态意图行（先落盘再通知；对账见 CLFBackgroundShellManager）
inline constexpr const char* kBackgroundJobLaunch = "background_job_launch";
    inline constexpr const char* kBackgroundJobFinish = "background_job_finish";
    inline constexpr const char* kSubagentLaunch = "subagent_launch";
    inline constexpr const char* kSubagentFinish = "subagent_finish";
} // namespace JsonlType

class CLFMessageCodec {
public:
    // 序列化消息数组为 JSON（含 version/messageCount/saved_at/title 元字段）
    // skills: 已加载的知识库名称列表，非空时写入 "skills" 数组
    // summary: 会话摘要，非空且 m_valid 时写入 "summary" 对象
    // savedAt / title 为空时不写入对应字段
    // todos: 待办清单（S2-6），非空时写入 "todos" 数组
    static std::string serialize(const std::vector<CLFMessage>& messages,
                                  const std::string& savedAt = "",
                                  const std::string& title = "",
                                  const std::vector<std::string>& skills = {},
                                  const CLFSessionSummary* summary = nullptr,
                                  const std::vector<CLFTodoItem>& todos = {});

    // 从 JSON 解析消息数组（拦截 nlohmann 异常，失败返回空）
    static std::vector<CLFMessage> parse(const std::string& jsonData);

    // 从 JSON 解析为可选格式（带 version/saved_at/title/skills/summary 解析）
    // outSkills / outSummary: 解析对应字段（nullptr = 不读取）
    static std::vector<CLFMessage> parseFull(const std::string& jsonData,
                                              int* outVersion = nullptr,
                                              std::string* outSavedAt = nullptr,
                                              std::string* outTitle = nullptr,
                                              std::vector<std::string>* outSkills = nullptr,
                                              CLFSessionSummary* outSummary = nullptr,
                                              std::vector<CLFTodoItem>* outTodos = nullptr);

    // —— jsonl 行编解码（设计-会话追加式保存.jsonl.md §3.2/§3.9，2026-09-02）——
    // 每行一个自包含 JSON 对象，"type" 字段区分（header/turn/todo_snapshot/complete/summary）
    // 序列化失败返回空串（调用方 warn + 跳过）；解析失败或 type 不匹配返回 false
    // 行解析收 nlohmann::json 对象（loadJsonl 逐行 parse 后分发，避免二次解析）
    // example:
    //   std::string line = CLFMessageCodec::serializeTurnLine(msgs, ts, &todos);
    //   std::vector<CLFMessage> out; bool ok = CLFMessageCodec::parseTurnLine(obj, out);
    static std::string serializeHeaderLine(const std::string& title,
                                           const std::string& startedAt,
                                           const std::string& sessionId,
                                           const std::string& model,
                                           const std::vector<std::string>& skills = {});
    // turnId：回合稳定 id（分册 2 新增字段——跨面对齐键；空串 = 不写，
    // 老调用点零改动）；老文件无此字段解析时兼容跳过
    static std::string serializeTurnLine(const std::vector<CLFMessage>& messages,
                                         const std::string& ts,
                                         const std::vector<CLFTodoItem>* todos = nullptr,
                                         const std::string& turnId = "");
    static std::string serializeTodoSnapshot(const std::vector<CLFTodoItem>& todos,
                                             const std::string& ts);
    static std::string serializeCompleteLine(const std::vector<CLFTodoItem>& todos,
                                             const std::string& ts);
    static std::string serializeSummaryLine(const CLFSessionSummary& summary,
                                            const std::string& ts);
    // 工具事件明细行（分册 2 §2.2）：一行一工具，回合末随 turn 落盘
    static std::string serializeEventLog(const std::string& turnId,
                                         const std::string& ts,
                                         const std::string& callId,
                                         const std::string& name,
                                         bool ok,
                                         const std::string& summary,
                                         uint64_t seq,
                                         const std::vector<CLFImageRef>& images = {});
    // B 后台 shell 意图行（§六）：finish 不落 stdout/stderr 全文
    static std::string serializeBackgroundJobLaunchLine(const std::string& taskId,
                                                        const std::string& label,
                                                        const std::string& command,
                                                        const std::string& cwd,
                                                        const std::string& ts);
    static std::string serializeBackgroundJobFinishLine(const std::string& taskId,
                                                        const std::string& status,
                                                        int exitCode,
                                                        long long durationMs,
                                                        const std::string& detail,
                                                        const std::string& ts);
    // S5 subagent 持久化（设计 §3.6c）：finish 同 taskId 至多一条
    static std::string serializeSubagentLaunchLine(const std::string& taskId,
                                                   const std::string& name,
                                                   const std::string& brief,
                                                   const std::string& turnId,
                                                   int depth,
                                                   const std::string& ts);
    static std::string serializeSubagentFinishLine(const std::string& taskId,
                                                   const std::string& name,
                                                   const std::string& status,
                                                   const std::string& text,
                                                   long long tokens,
                                                   long long durationMs,
                                                   const std::string& cancelSource,
                                                   const std::string& ts);

    // 多模态 v2.4 §4.6：图片引用四持久字段往返。绝不序列化/恢复 transient tag。
    static nlohmann::json imagesToJson(const std::vector<CLFImageRef>& images);
    static std::vector<CLFImageRef> imagesFromJson(const nlohmann::json& arr);

    static bool parseTurnLine(const nlohmann::json& obj,
                              std::vector<CLFMessage>& outMessages,
                              std::vector<CLFTodoItem>* outTodos = nullptr,
                              std::string* outTs = nullptr);
    static bool parseTodoSnapshotLine(const nlohmann::json& obj,
                                      std::vector<CLFTodoItem>& outTodos);
    static bool parseCompleteLine(const nlohmann::json& obj,
                                  std::vector<CLFTodoItem>& outTodos);
    static bool parseSummaryLine(const nlohmann::json& obj,
                                 CLFSessionSummary& outSummary);
    static bool parseHeaderLine(const nlohmann::json& obj,
                                std::string* outTitle = nullptr,
                                std::string* outStartedAt = nullptr,
                                std::string* outSessionId = nullptr,
                                std::string* outModel = nullptr,
                                std::vector<std::string>* outSkills = nullptr);
};

} // namespace CLF::CLFCore
