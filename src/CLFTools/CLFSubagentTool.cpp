// CLFSubagentTool.cpp — subagent 工具注册与 handler 实现（S2）

#include "CLFTools/CLFSubagentTool.hpp"

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFSubagentManager.hpp"

#include <cctype>
#include <string>

#include <nlohmann/json.hpp>

namespace CLF::CLFTools {

namespace {

std::string jsonError(const std::string& message) {
    return nlohmann::json{{"success", false}, {"error", message}}.dump();
}

bool allWhitespace(const std::string& s) {
    for (unsigned char c : s) if (!std::isspace(c)) return false;
    return true;
}

// 设计 v3 §4.2：工具层恒定追加子代理任务书/输出契约，模型不可省。
const char* kSubagentBriefPrefix =
    "[子代理任务]\n"
    "你是由父 agent 派发的子代理，在独立上下文中执行下列任务。\n"
    "- 无法与用户交互：不要提问、不要等待确认；需要用户确认的操作会被自动拒绝。\n"
    "- 自主完成：缺少信息时用工具查证；无法完成时如实报告卡点，不要编造。\n"
    "- 只做任务范围内的事；只改任务书允许改的文件；不要碰其他子代理的文件。\n"
    "任务：\n";

const char* kSubagentBriefSuffix =
    "\n\n完成后用最后一条消息回报（不要复述执行过程）：\n"
    "1. 结论：完成 / 部分完成 / 未完成\n"
    "2. 关键产出：改了哪些文件、得出什么结论（只列结果）\n"
    "3. 未完成项与原因\n"
    "4. 需要父级知道的意外/风险/待决策点\n";

std::string buildSubagentBrief(const std::string& prompt) {
    return std::string(kSubagentBriefPrefix) + prompt + kSubagentBriefSuffix;
}

std::string subagentHandler(CLF::CLFCore::CLFSubagentManager* manager,
                            CLF::CLFCore::CLFAgentLoop* agent,
                            const std::string& argsJson) {
    if (!manager) return jsonError("子代理管理器未装配");
    nlohmann::json args;
    try {
        args = nlohmann::json::parse(argsJson);
    } catch (...) {
        return jsonError("参数不是合法 JSON");
    }
    if (!args.is_object()) return jsonError("参数必须是 JSON 对象");
    if (!args.contains("description") || !args["description"].is_string()) {
        return jsonError("缺少 description 字符串");
    }
    if (!args.contains("prompt") || !args["prompt"].is_string()) {
        return jsonError("缺少 prompt 字符串");
    }
    const std::string description = args["description"].get<std::string>();
    const std::string prompt = args["prompt"].get<std::string>();
    if (description.empty() || allWhitespace(description)) {
        return jsonError("description 不能为空");
    }
    if (prompt.empty() || allWhitespace(prompt)) {
        return jsonError("prompt 不能为空");
    }

    const std::string brief = buildSubagentBrief(prompt);
    const std::string turnId = agent ? agent->getCurrentTurnId() : std::string();
    std::string taskId, error;
    if (!manager->launch(description, brief, turnId, taskId, error)) {
        return jsonError(error.empty() ? "子代理启动失败" : error);
    }
    return nlohmann::json{
        {"success", true},
        {"content", "started subagent " + description + " (" + taskId + ")"},
        {"taskId", taskId},
    }.dump();
}

} // namespace

void registerSubagentTool(CLF::CLFCore::CLFAgentLoop& agent,
                          CLF::CLFCore::CLFSubagentManager* manager) {
    using CLF::CLFCore::CLFTool;
    if (!manager) return;
    for (const auto& existing : agent.getTools()) {
        if (existing.m_name == "subagent") return;   // 幂等：同一 agent 不重复注册
    }

    CLFTool tool;
    tool.m_name = "subagent";
    tool.m_description =
        "当用户要求审查、分析或对比 3 个及以上文件，或明确要求用子代理时，必须先调用本工具派发，不要自己逐个读文件代劳。"
        "把一个自包含的子任务派给独立上下文的子代理，异步执行，结果稍后以消息形式返回。"
        "子代理看不到当前对话，prompt 必须自包含。本工具不等待结果：派发后请结束本轮或继续其他工作。"
        "任务书里请写清允许改动的文件范围；同一文件不要同时派给两个子代理。"
        "一次最多同时运行 2 个（超出会被拒绝）。适用于需要读大量内容、只需结论的探索/审查；"
        "一条命令能出结果、或需要用户确认的事不要派。";
    tool.m_parametersSchema = R"({
        "type": "object",
        "properties": {
            "description": {"type": "string", "description": "3-5 个词的短名，用于任务列表与通知"},
            "prompt": {"type": "string", "description": "自包含任务书：目标、范围（允许改哪些文件）、约束、期望产出"}
        },
        "required": ["description", "prompt"]
    })";
    tool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
    tool.m_isConcurrencySafe = [](const std::string&) { return true; };
    tool.m_handler = [manager, &agent](const std::string& args) {
        return subagentHandler(manager, &agent, args);
    };
    agent.registerTool(std::move(tool));
}

} // namespace CLF::CLFTools
