// qa_CLFAskUserQuestion.cpp — ask_user_question schema/动态内容/结果映射/注册测试
#include <boost/ut.hpp>

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFConsentManager.hpp"
#include "CLFTools/CLFBuiltinTools.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using namespace boost::ut;
using namespace CLF::CLFCore;
using nlohmann::json;

namespace {

CLFInteractionPrompt gLastPrompt;
CLFInteractionResult gNextResult{CLFInteractionChoice::Answered, "", {"A", "C"}};

void installHandler(CLFAgentLoop& agent) {
    gLastPrompt = {};
    gNextResult = {CLFInteractionChoice::Answered, "", {"A", "C"}};
    agent.setQuestionUiHandler([](const CLFInteractionPrompt& p) {
        gLastPrompt = p;
        return gNextResult;
    });
}

json call(CLFAgentLoop& agent, const json& j) {
    return json::parse(CLF::CLFTools::askUserQuestionHandlerImpl(j.dump(), agent));
}

} // namespace

const boost::ut::suite<"CLFAskUserQuestion"> tests = [] {
    "F-02 schema validation rejects bad args without UI"_test = [] {
        CLFAgentConfig config;
        CLFAgentLoop agent(config);
        installHandler(agent);
        gLastPrompt.m_header = "NOT_CALLED";
        auto expectInvalid = [&](const json& j) {
            gLastPrompt.m_header = "NOT_CALLED";
            const auto r = call(agent, j);
            expect(r["success"] == false);
            expect(r.contains("error"));
            expect(gLastPrompt.m_header == "NOT_CALLED");
        };
        expectInvalid(json::object());
        expectInvalid({{"question", ""}});
        expectInvalid({{"question", "   "}});
        expectInvalid({{"question", std::string(2001, 'a')}});
        expectInvalid({{"question", "ok"}, {"header", std::string(41, 'h')}});
        expectInvalid({{"question", "ok"}, {"options", "not-array"}});
        auto opt = [](const std::string& label) { return json{{"label", label}}; };
        auto withOptions = [](const json& arr) { return json{{"question", "ok"}, {"options", arr}}; };
        json seven = json::array();
        for (char c = 'a'; c <= 'g'; ++c) seven.push_back(opt(std::string(1, c)));
        expectInvalid(withOptions(seven));
        expectInvalid(withOptions(json::array({opt("A"), opt("A")})));
        expectInvalid(withOptions(json::array({opt("A"), opt("Chat about this…")})));
        expectInvalid(withOptions(json::array({opt("")})));
        expectInvalid(withOptions(json::array({json{{"label", "A"}, {"description", std::string(201, 'd')}}})));
        expectInvalid(json{{"question", "ok"}, {"options", json::array()}, {"multi_select", true}});
        expectInvalid(json{{"question", "ok"}, {"options", json::array()}, {"allow_free_text", false}});
        expectInvalid(json{{"question", "ok"}, {"unknown_field", 1}});
        expectInvalid(json{{"question", "ok"}, {"multi_select", "yes"}});
        expectInvalid(withOptions(json::array({json{{"label", "A"}, {"extra", 1}}})));
    };

    "F-03 dynamic content preserved; selected multi result returned"_test = [] {
        CLFAgentConfig config;
        CLFAgentLoop agent(config);
        installHandler(agent);
        gNextResult = {CLFInteractionChoice::Answered, "", {"苹果", "香蕉"}};
        json args = {
            {"header", "水果选择"}, {"question", "请选择喜欢的水果（可多选）"},
            {"multi_select", true}, {"allow_free_text", true}};
        args["options"] = json::array({
            json{{"label", "苹果"}, {"description", "红色"}},
            json{{"label", "香蕉"}, {"description", "黄色"}},
            json{{"label", "梨"}}});
        const auto r = call(agent, args);
        expect(r["success"] == true);
        expect(r["answer"] == "");
        expect(r["selected"] == json::array({"苹果", "香蕉"}));
        expect(r["content"].get<std::string>().find("苹果") != std::string::npos);
        expect(gLastPrompt.m_question);
        expect(gLastPrompt.m_actionType == "ask_user_question");
        expect(gLastPrompt.m_header == "水果选择");
        expect(gLastPrompt.m_prompt == "请选择喜欢的水果（可多选）");
        expect(gLastPrompt.m_multiSelect);
        expect(gLastPrompt.m_allowFreeText);
        expect(gLastPrompt.m_options.size() == 3u);
        expect(gLastPrompt.m_options[0].m_label == "苹果");
        expect(gLastPrompt.m_options[0].m_description == "红色");
    };

    "F free text/pure input contracts"_test = [] {
        CLFAgentConfig config;
        CLFAgentLoop agent(config);
        installHandler(agent);
        gNextResult = {CLFInteractionChoice::Answered, "自定义回答", {}};
        auto r = call(agent, {{"question", "请说明原因"}, {"allow_free_text", true}});
        expect(r["success"] == true);
        expect(r["answer"] == "自定义回答");
        expect(r["selected"].empty());
        expect(gLastPrompt.m_options.empty());
        expect(gLastPrompt.m_allowFreeText == false); // 无 options 由 Terminal 直接进入纯输入框
        expect(r["content"].get<std::string>().find("自定义回答") != std::string::npos);

        installHandler(agent);
        gNextResult = {CLFInteractionChoice::Answered, "", {"A"}};
        json selArgs = {{"question", "选一个"}, {"allow_free_text", false}};
        selArgs["options"] = json::array({json{{"label", "A"}}, json{{"label", "B"}}});
        r = call(agent, selArgs);
        expect(r["success"] == true);
        expect(!gLastPrompt.m_multiSelect);
        expect(!gLastPrompt.m_allowFreeText);
        expect(gLastPrompt.m_options.size() == 2u);
    };

    "F-04 cancel timeout unavailable mapping"_test = [] {
        CLFAgentConfig config;
        CLFAgentLoop agent(config);
        installHandler(agent);
        gNextResult.m_choice = CLFInteractionChoice::Cancel;
        auto r = call(agent, {{"question", "Q"}});
        expect(r["success"] == false && r["error"] == "user_cancelled");
        gNextResult.m_choice = CLFInteractionChoice::Timeout;
        r = call(agent, {{"question", "Q"}});
        expect(r["success"] == false && r["error"] == "user_timeout");
        agent.setQuestionUiHandler({});
        r = call(agent, {{"question", "Q"}});
        expect(r["success"] == false && r["error"] == "ask_user_question_unavailable");
    };

    "F-01 registration: interactive tool exists, risk read, exclusive"_test = [] {
        CLFAgentConfig config;
        CLFAgentLoop agent(config);
        installHandler(agent);
        CLF::CLFTools::registerAskUserQuestionTool(agent);
        const CLFTool* found = nullptr;
        for (const auto& t : agent.getTools()) if (t.m_name == "ask_user_question") found = &t;
        expect(found != nullptr);
        if (found) {
            expect(found->m_risk == CLFToolRisk::Read);
            expect(!found->m_concludesTurn);
            expect(found->m_isConcurrencySafe && !found->m_isConcurrencySafe("{}"));
            gNextResult = {CLFInteractionChoice::Answered, "", {"A"}};
            const auto raw = found->m_handler(R"({"question":"Q","options":[{"label":"A"}]})");
            const auto r = json::parse(raw);
            expect(r["success"] == true);
            expect(r["selected"] == json::array({"A"}));
        }
        expect(agent.getConsentManager().listGrants().empty());
        expect(agent.getConsentManager().generation() == 0);
    };
};

int main() {}
