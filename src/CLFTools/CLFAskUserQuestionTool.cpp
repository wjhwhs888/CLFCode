#include "CLFTools/CLFBuiltinTools.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFConsentManager.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace CLF::CLFTools {
namespace {

constexpr const char* kChatAbout = "Chat about this…";

std::string trimAscii(const std::string& s) {
    std::size_t a = 0, b = s.size();
    auto asciiSpace = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (a < b && asciiSpace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && asciiSpace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::size_t utf8Chars(const std::string& s) {
    std::size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0u) != 0x80u) ++n;
    return n;
}

bool hasControl(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20u && c != '\n' && c != '\t') return true;
        if (c == 0x7Fu) return true;
    }
    return false;
}

std::string fail(const std::string& code, const std::string& message) {
    return nlohmann::json{{"success", false}, {"error", code}, {"content", message}}.dump();
}

} // namespace

std::string askUserQuestionHandlerImpl(const std::string& argsJson,
                                       CLF::CLFCore::CLFAgentLoop& agent) {
    using namespace CLF::CLFCore;
    nlohmann::json args;
    try { args = nlohmann::json::parse(argsJson); }
    catch (...) { return fail("invalid_question", "参数不是合法 JSON 对象"); }
    if (!args.is_object()) return fail("invalid_question", "参数必须是对象");
    for (const auto& [key, value] : args.items()) {
        (void)value;
        if (key != "header" && key != "question" && key != "options" &&
            key != "multi_select" && key != "allow_free_text")
            return fail("invalid_question", "不支持的字段: " + key);
    }
    if (!args.contains("question") || !args["question"].is_string())
        return fail("invalid_question", "question 必须是字符串");
    const std::string question = args["question"].get<std::string>();
    if (trimAscii(question).empty() || utf8Chars(question) > 2000 || hasControl(question))
        return fail("invalid_question", "question 长度需为 1..2000 字符且不得含非法控制字符");

    CLFInteractionPrompt prompt;
    prompt.m_question = true;
    prompt.m_actionType = "ask_user_question";
    prompt.m_prompt = question;
    if (args.contains("header")) {
        if (!args["header"].is_string()) return fail("invalid_question", "header 必须是字符串");
        prompt.m_header = args["header"].get<std::string>();
        if (utf8Chars(prompt.m_header) > 40 || hasControl(prompt.m_header))
            return fail("invalid_question", "header 不得超过 40 字符或含非法控制字符");
    }
    bool multi = false;
    if (args.contains("multi_select")) {
        if (!args["multi_select"].is_boolean()) return fail("invalid_question", "multi_select 必须是布尔值");
        multi = args["multi_select"].get<bool>();
    }
    bool allowFree = true;
    if (args.contains("allow_free_text")) {
        if (!args["allow_free_text"].is_boolean()) return fail("invalid_question", "allow_free_text 必须是布尔值");
        allowFree = args["allow_free_text"].get<bool>();
    }
    if (args.contains("options")) {
        if (!args["options"].is_array()) return fail("invalid_question", "options 必须是数组");
        const auto& options = args["options"];
        if (options.size() > 6) return fail("invalid_question", "options 最多 6 个");
        std::set<std::string> labels;
        for (const auto& item : options) {
            if (!item.is_object()) return fail("invalid_question", "option 必须是对象");
            for (const auto& [key, value] : item.items()) {
                (void)value;
                if (key != "label" && key != "description")
                    return fail("invalid_question", "option 只接受 label/description");
            }
            if (!item.contains("label") || !item["label"].is_string())
                return fail("invalid_question", "option 缺少字符串 label");
            CLFQuestionOption opt;
            opt.m_label = item["label"].get<std::string>();
            if (trimAscii(opt.m_label).empty() || utf8Chars(opt.m_label) > 80 || hasControl(opt.m_label))
                return fail("invalid_question", "option label 长度需为 1..80 字符");
            if (opt.m_label == kChatAbout)
                return fail("invalid_question", "label 不得使用保留项 Chat about this…");
            if (!labels.insert(opt.m_label).second)
                return fail("invalid_question", "option label 不得重复");
            if (item.contains("description")) {
                if (!item["description"].is_string()) return fail("invalid_question", "description 必须是字符串");
                opt.m_description = item["description"].get<std::string>();
                if (utf8Chars(opt.m_description) > 200 || hasControl(opt.m_description))
                    return fail("invalid_question", "description 不得超过 200 字符或含非法控制字符");
            }
            prompt.m_options.push_back(std::move(opt));
        }
    }
    if (prompt.m_options.empty()) {
        if (multi) return fail("invalid_question", "无 options 时 multi_select 必须为 false");
        if (!allowFree) return fail("invalid_question", "无 options 时必须允许自由文本");
    } else {
        prompt.m_multiSelect = multi;
        prompt.m_allowFreeText = allowFree;
    }

    const CLFInteractionResult result = agent.askUserQuestion(prompt);
    if (result.m_choice == CLFInteractionChoice::Answered) {
        std::string display;
        if (!result.m_selected.empty()) {
            for (std::size_t i = 0; i < result.m_selected.size(); ++i) {
                if (i) display += "、";
                display += result.m_selected[i];
            }
        } else {
            display = result.m_answer;
        }
        return nlohmann::json{{"success", true},
                              {"content", "用户回答：" + display},
                              {"answer", result.m_answer},
                              {"selected", result.m_selected}}.dump();
    }
    if (result.m_choice == CLFInteractionChoice::Timeout)
        return fail("user_timeout", "等待用户回答超时");
    if (result.m_choice == CLFInteractionChoice::Cancel)
        return fail("user_cancelled", "用户取消了提问");
    return fail("ask_user_question_unavailable", "当前无法向用户提问");
}

void registerAskUserQuestionTool(CLF::CLFCore::CLFAgentLoop& agent) {
    using CLF::CLFCore::CLFTool;
    CLFTool tool;
    tool.m_name = "ask_user_question";
    tool.m_description =
        "向用户提出一个结构化问题并等待回答。仅在确需用户补充信息/做选择时使用；"
        "不能用于请求执行命令、写文件或 CUA 权限。options 1..6 个；"
        "multi_select=true 时用户可多选（Space 选中/取消，Enter 提交）；"
        "allow_free_text=true 时末尾提供 Chat about this…（自选文本）；"
        "options 为空时直接是自由文本输入框。一次只问一个问题。";
    tool.m_parametersSchema = R"({
      "type":"object",
      "properties":{
        "header":{"type":"string","description":"可选短标题，≤40字符"},
        "question":{"type":"string","description":"问题正文，必填，1..2000字符"},
        "options":{"type":"array","description":"可选答案选项（1..6）；省略/空数组=自由文本输入框",
          "items":{"type":"object","properties":{"label":{"type":"string","description":"选项文字"},"description":{"type":"string","description":"可选说明"}},"required":["label"],"additionalProperties":false}},
        "multi_select":{"type":"boolean","description":"有 options 时是否多选，默认 false"},
        "allow_free_text":{"type":"boolean","description":"有 options 时是否追加 Chat about this… 自选文本入口，默认 true"}
      },
      "required":["question"],
      "additionalProperties":false
    })";
    tool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
    tool.m_isConcurrencySafe = [](const std::string&) { return false; };
    tool.m_handler = [&agent](const std::string& args) {
        return askUserQuestionHandlerImpl(args, agent);
    };
    agent.registerTool(tool);
}

} // namespace CLF::CLFTools
