// CLFBackgroundShellTool.cpp — run_command_background 注册与 handler 实现

#include "CLFTools/CLFBackgroundShellTool.hpp"

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFTypes/CLFTextUtil.hpp"

#include <cctype>
#include <filesystem>
#include <string>

#include <nlohmann/json.hpp>

namespace CLF::CLFTools {

namespace {

std::string jsonError(const std::string& message) {
    return nlohmann::json{{"success", false}, {"error", message}}.dump();
}

bool allWhitespace(const std::string& s) {
    for (unsigned char c : s) {
        if (!std::isspace(c)) return false;
    }
    return true;
}

std::string runBackgroundCommandHandler(CLF::CLFCore::CLFBackgroundShellManager* manager,
                                        const std::string& argsJson) {
    if (!manager) return jsonError("后台任务管理器未装配");
    nlohmann::json args;
    try {
        args = nlohmann::json::parse(argsJson);
    } catch (...) {
        return jsonError("参数不是合法 JSON");
    }
    if (!args.is_object()) return jsonError("参数必须是 JSON 对象");

    for (auto it = args.begin(); it != args.end(); ++it) {
        if (it.key() != "command" && it.key() != "cwd") {
            return jsonError("未知参数: " + it.key());
        }
    }
    if (!args.contains("command") || !args["command"].is_string()) {
        return jsonError("缺少 command 字符串");
    }
    const std::string command = args["command"].get<std::string>();
    if (command.empty() || allWhitespace(command)) {
        return jsonError("command 不能为空");
    }
    std::string cwd;
    if (args.contains("cwd")) {
        if (!args["cwd"].is_string()) return jsonError("cwd 必须是字符串");
        cwd = args["cwd"].get<std::string>();
    }
    if (!cwd.empty()) {
        std::error_code ec;
        const std::string root = std::filesystem::current_path(ec).u8string();
        std::string boundErr;
        if (!CLF::CLFCore::CLFTextUtil::isWithinWorkspaceOf(root, cwd, boundErr)) {
            return jsonError("cwd 无效：" + boundErr);
        }
    }

    std::string taskId;
    std::string launchError;
    if (!manager->launch(command, cwd, taskId, launchError)) {
        if (launchError.empty()) launchError = "failed to launch background command";
        return jsonError(launchError);
    }
    nlohmann::json ok;
    ok["success"] = true;
    ok["taskId"] = taskId;
    ok["content"] = "started background command " + taskId
                  + " (" + CLF::CLFCore::makeBackgroundJobLabel(command) + ")";
    return ok.dump();
}

} // namespace

void registerBackgroundShellTools(CLF::CLFCore::CLFAgentLoop& agent,
                                  CLF::CLFCore::CLFBackgroundShellManager* manager) {
    if (!manager) return;

    CLF::CLFCore::CLFTool tool;
    tool.m_name = "run_command_background";
    tool.m_description =
        "在后台启动一条 Shell 命令并立即返回 job id（不等待结束）。"
        "适用于 dev server、watch、长构建等长时命令；短命令且立刻要结果请继续用 execute_command。"
        "启动后不要轮询、不要重复启动同一命令；完成/失败会自动通知（默认自动唤醒）。"
        "可用 /background list 查看、/background kill <id|all> 取消；并发上限由配置控制。";
    tool.m_parametersSchema = R"({
        "type": "object",
        "properties": {
            "command": {"type": "string", "description": "要后台执行的 Shell 命令（立即返回 job id，不等待结束）"},
            "cwd": {"type": "string", "description": "工作目录（须位于工作区内），省略则用当前目录"}
        },
        "required": ["command"],
        "additionalProperties": false
    })";
    tool.m_risk = CLF::CLFCore::CLFToolRisk::Command;
    tool.m_concludesTurn = false;
    // m_isConcurrencySafe 留空 = 独占（fail-closed）
    tool.m_handler = [manager](const std::string& args) {
        return runBackgroundCommandHandler(manager, args);
    };
    agent.registerTool(tool);
}

} // namespace CLF::CLFTools
