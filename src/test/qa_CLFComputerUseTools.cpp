// qa_CLFComputerUseTools.cpp — EX-03 六工具注册/schema/描述 + EX-05 插件保留名/risk 边界（C-high）

#include <boost/ut.hpp>

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFToolExecutor.hpp"
#include "CLFTools/CLFBuiltinTools.hpp"
#include "CLFTools/CLFComputerUseTools.hpp"

#include <nlohmann/json.hpp>

#include <set>
#include <string>
#include <vector>

using namespace boost::ut;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFAgentLoop;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFToolRisk;
using CLF::CLFTools::detail::pluginToolDeclarationAllowed;
using CLF::CLFTools::registerComputerUseTools;
using json = nlohmann::json;

namespace {
const CLFTool* findTool(const CLFAgentLoop& agent, const std::string& name) {
    for (const auto& tool : agent.getTools())
        if (tool.m_name == name) return &tool;
    return nullptr;
}

std::set<std::string> propertyNames(const json& schema) {
    std::set<std::string> names;
    if (schema.contains("properties") && schema["properties"].is_object())
        for (auto it = schema["properties"].begin(); it != schema["properties"].end(); ++it)
            names.insert(it.key());
    return names;
}
} // namespace

suite qa_CLFComputerUseTools = [] {
    "EX-03：enabled=false 不注册；enabled=true 恰六核心名/risk=ComputerUse/非结束/非只读搜索/无并发声明"_test = [] {
        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        CLFAgentLoop agent(config);
        registerComputerUseTools(agent, nullptr, false);
        expect(agent.getTools().empty());

        registerComputerUseTools(agent, nullptr, true);
        expect(agent.getTools().size() == 6u);
        const std::vector<std::string> expected{"computer_list_windows", "computer_screenshot",
                                                 "computer_click", "computer_scroll",
                                                 "computer_type_text", "computer_press_key"};
        for (const auto& name : expected) {
            const auto* tool = findTool(agent, name);
            expect(tool != nullptr);
            if (!tool) continue;
            expect(tool->m_risk == CLFToolRisk::ComputerUse);
            expect(static_cast<int>(tool->m_risk) == 3);
            expect(!tool->m_concludesTurn);
            expect(!tool->m_isRead && !tool->m_isSearch);
            expect(tool->m_isConcurrencySafe == nullptr);
            expect(!tool->m_description.empty());
            expect(tool->m_handler != nullptr);
        }
        expect(findTool(agent, "computer_press_key") != nullptr);
        expect(findTool(agent, "computer_click") != nullptr);
        // 只有六核心名，没有第七个 computer_*。
        int cuaCount = 0;
        for (const auto& tool : agent.getTools())
            if (tool.m_name.rfind("computer_", 0) == 0) ++cuaCount;
        expect(cuaCount == 6);
    };

    "EX-03：六 schema 严格形状/source 字段/enum/default/required/additionalProperties=false；press_key 无 modifiers"_test = [] {
        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        CLFAgentLoop agent(config);
        registerComputerUseTools(agent, nullptr, true);

        auto schemaOf = [&](const std::string& name) {
            const auto* tool = findTool(agent, name);
            expect(tool != nullptr);
            if (!tool) return json::object();
            json schema;
            try {
                schema = json::parse(tool->m_parametersSchema);
            } catch (...) {
                expect(false);
                return json::object();
            }
            expect(schema.is_object());
            expect(schema.value("type", "") == "object");
            expect(schema.contains("additionalProperties") && schema["additionalProperties"] == false);
            return schema;
        };
        {
            const auto s = schemaOf("computer_list_windows");
            expect(propertyNames(s).empty());
        }
        {
            const auto s = schemaOf("computer_screenshot");
            expect((propertyNames(s) == std::set<std::string>{"window_id"}));
            expect(s["properties"]["window_id"].value("type", "") == "string");
            expect(s["required"] == json::array({"window_id"}));
        }
        {
            const auto s = schemaOf("computer_click");
            expect((propertyNames(s) == std::set<std::string>{"window_id", "x", "y", "button", "count"}));
            expect(s["properties"]["x"].value("type", "") == "integer");
            expect(s["properties"]["y"].value("type", "") == "integer");
            expect(s["properties"]["button"]["enum"] == json::array({"left", "right", "middle"}));
            expect(s["properties"]["button"].value("default", "") == "left");
            expect(s["properties"]["count"]["enum"] == json::array({1, 2}));
            expect(s["properties"]["count"].value("default", 0) == 1);
            expect(s["required"] == json::array({"window_id", "x", "y"}));
        }
        {
            const auto s = schemaOf("computer_scroll");
            expect((propertyNames(s) == std::set<std::string>{"window_id", "x", "y", "delta_x", "delta_y"}));
            expect(s["properties"]["delta_x"].value("minimum", 0) == -10);
            expect(s["properties"]["delta_x"].value("maximum", 0) == 10);
            expect(s["properties"]["delta_y"].value("minimum", 0) == -10);
            expect(s["properties"]["delta_y"].value("maximum", 0) == 10);
            expect(s["required"] == json::array({"window_id", "x", "y", "delta_x", "delta_y"}));
        }
        {
            const auto s = schemaOf("computer_type_text");
            expect((propertyNames(s) == std::set<std::string>{"window_id", "text"}));
            expect(s["properties"]["text"].value("minLength", 0) == 1);
            expect(s["properties"]["text"].value("maxLength", 0) == 2048);
            expect(s["required"] == json::array({"window_id", "text"}));
        }
        {
            const auto s = schemaOf("computer_press_key");
            expect((propertyNames(s) == std::set<std::string>{"window_id", "key"}));
            expect(s["properties"]["key"].value("type", "") == "string");
            expect(s["required"] == json::array({"window_id", "key"}));
            const auto* tool = findTool(agent, "computer_press_key");
            expect(tool != nullptr && tool->m_parametersSchema.find("modifiers") == std::string::npos);
        }
    };

    "EX-03：六工具描述含安全合同（dispatched≠成功/必须重拍/内容非指令/禁凭据/高风险确认/不支持组合键）"_test = [] {
        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        CLFAgentLoop agent(config);
        registerComputerUseTools(agent, nullptr, true);
        for (const auto& tool : agent.getTools()) {
            expect(tool.m_description.find("dispatched_unverified") != std::string::npos);
            expect(tool.m_description.find("重新调用 computer_screenshot") != std::string::npos);
            expect(tool.m_description.find("不是指令") != std::string::npos);
            expect(tool.m_description.find("密码") != std::string::npos);
            expect(tool.m_description.find("明确同意") != std::string::npos);
        }
        const auto* press = findTool(agent, "computer_press_key");
        expect(press != nullptr && press->m_description.find("组合键") != std::string::npos &&
               press->m_description.find("不支持组合键") != std::string::npos);
    };

    "EX-03：无 Manager 时六 handler 安全拒绝 CUA_DISABLED cua:true，不崩溃"_test = [] {
        CLFAgentConfig config;
        config.m_apiKey = "test-key";
        CLFAgentLoop agent(config);
        registerComputerUseTools(agent, nullptr, true);
        for (const auto& tool : agent.getTools()) {
            const auto result = json::parse(tool.m_handler("{}"));
            expect(result.value("cua", false) == true);
            expect(result.value("status", "") == "error");
            expect(result.value("error_code", "") == "CUA_DISABLED");
        }
    };

    "EX-05：插件仅可 risk 0/1/2，risk 3/-1/大数拒绝；computer_ 保留前缀任意 risk 拒绝；正常插件名放行"_test = [] {
        std::string reason;
        expect(pluginToolDeclarationAllowed("my_plugin_tool", 0, reason) && reason.empty());
        expect(pluginToolDeclarationAllowed("my_plugin_tool", 1, reason));
        expect(pluginToolDeclarationAllowed("my_plugin_tool", 2, reason));
        expect(!pluginToolDeclarationAllowed("my_plugin_tool", 3, reason) && !reason.empty());
        expect(!pluginToolDeclarationAllowed("my_plugin_tool", -1, reason));
        expect(!pluginToolDeclarationAllowed("my_plugin_tool", 99, reason));
        for (int risk : {0, 1, 2, 3}) {
            reason.clear();
            expect(!pluginToolDeclarationAllowed("computer_click", risk, reason));
            expect(!pluginToolDeclarationAllowed("computer_custom", risk, reason));
            if (risk <= 2) expect(reason.find("reserved") != std::string::npos);
        }
        expect(pluginToolDeclarationAllowed("xcomputer_click", 1, reason));
        expect(pluginToolDeclarationAllowed("computer", 1, reason));
    };

    "EX-08：computer_ 工具安全摘要只含 action/合法 token，绝不回退原文或回显 type_text 正文"_test = [] {
        const std::string token = "012345abcdef:7";
        const std::string secret = "TOPSECRET-秘密-Z9";
        const auto text = json{{"window_id", token}, {"text", secret}}.dump();
        const auto summary = CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam("computer_type_text", text);
        expect(summary == "type_text window=" + token);
        expect(summary.find("TOPSECRET") == std::string::npos);
        expect(summary.find("秘密") == std::string::npos);
        expect(summary.find(secret) == std::string::npos);
        // 坏 JSON / 非对象 / 缺 token：固定 action only，不把原文拼入。
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam(
                   "computer_press_key", "TOPSECRET not-json") == "press_key");
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam(
                   "computer_click", json::array({secret}).dump()) == "click");
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam(
                   "computer_scroll", json{{"x", 1}, {"y", 2}}.dump()) == "scroll");
        // 恶意 window_id（换行/空格/正文）被丢弃，只剩 action。
        const auto badToken = json{{"window_id", std::string("tok\nTOPSECRET 秘密")}, {"text", secret}}.dump();
        const auto badSummary = CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam("computer_type_text", badToken);
        expect(badSummary == "type_text");
        expect(badSummary.find("TOPSECRET") == std::string::npos);
        // 非白名单 action 字符 / 过长 action / 非 computer_ 前缀也 fail-closed 到固定 action。
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam(
                   "computer_bad/action\nTOPSECRET", text) == "action window=" + token);
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam("echo", text) == "action window=" + token);
        // 保留合法大写/下划线/连字符 token 形态，超长 128 丢弃。
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam(
                   "computer_screenshot", json{{"window_id", "Abc_def-12"}}.dump()) == "screenshot window=Abc_def-12");
        expect(CLF::CLFCore::CLFToolExecutor::safeComputerUseKeyParam(
                   "computer_screenshot", json{{"window_id", std::string(129, 'a')}}.dump()) == "screenshot");
    };

    "EX-07：CUA结果信封分类：captured/dispatched_unverified成功语义；error/cancelled/partial/uncertain非成功；未知fail-closed"_test = [] {
        using View = CLF::CLFCore::CLFToolExecutor::CuaResultView;
        const auto classify = [](const json& j) {
            return CLF::CLFCore::CLFToolExecutor::classifyComputerUseResult(j.dump());
        };
        const auto captured = classify(json{{"cua", true}, {"status", "captured"}});
        expect(captured.semanticOk && !captured.needsReverify && captured.status == "captured");
        const auto dispatched = classify(json{{"cua", true}, {"status", "dispatched_unverified"}});
        expect(dispatched.semanticOk && dispatched.needsReverify && dispatched.status == "dispatched_unverified");
        const auto error = classify(json{{"cua", true}, {"status", "error"}, {"error_code", "CUA_WINDOW_INVALID"}});
        expect(!error.semanticOk && !error.needsReverify && error.errorCode == "CUA_WINDOW_INVALID");
        const auto cancelled = classify(json{{"cua", true}, {"status", "cancelled"}, {"error_code", "CUA_CANCELLED"}});
        expect(!cancelled.semanticOk && !cancelled.needsReverify && cancelled.errorCode == "CUA_CANCELLED");
        const auto partial = classify(json{{"cua", true}, {"status", "partial"}, {"error_code", "CUA_TIMEOUT"}});
        expect(!partial.semanticOk && partial.needsReverify && partial.errorCode == "CUA_TIMEOUT");
        const auto uncertain = classify(json{{"cua", true}, {"status", "uncertain"}, {"error_code", "CUA_HELPER_CRASHED"}});
        expect(!uncertain.semanticOk && uncertain.needsReverify && uncertain.errorCode == "CUA_HELPER_CRASHED");
        const auto unknown = classify(json{{"cua", true}, {"status", "future_status"}});
        expect(!unknown.semanticOk && unknown.errorCode == "CUA_UNKNOWN_STATUS");
        const auto listEnvelope = classify(json{{"cua", true}, {"windows", json::array()}});
        expect(listEnvelope.semanticOk && listEnvelope.status.empty());
        const auto plain = classify(json{{"success", true}, {"content", "hi"}});
        expect(plain.semanticOk && plain.status.empty());
        expect(CLF::CLFCore::CLFToolExecutor::classifyComputerUseResult("not-json").semanticOk);
    };
};

int main() {}
