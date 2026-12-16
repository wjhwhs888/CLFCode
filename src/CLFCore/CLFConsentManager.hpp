// CLFConsentManager.hpp — 会话内用户授权/统一确认策略（统一确认与会话内授权设计）
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace CLF::CLFCore {

// 一次交互的最终结果。Permission: AllowOnce/AllowSession/Deny/Cancel/Timeout；
// Question: Answered/Cancel/Timeout/Deny（不进入授权表）。
enum class CLFInteractionChoice {
    AllowOnce, AllowSession, Deny, Cancel, Timeout, Answered
};

struct CLFInteractionResult {
    CLFInteractionChoice m_choice = CLFInteractionChoice::Deny;
    std::string m_answer;                    // Question 自由文本
    std::vector<std::string> m_selected;     // Question 选项 label（按原顺序）
};

struct CLFQuestionOption {
    std::string m_label;
    std::string m_description;
};

// Terminal/UI 使用的统一提示描述；Question 与 Permission 共用底部交互层。
struct CLFInteractionPrompt {
    bool m_question = false;
    std::string m_actionType;                // 权限：规范 actionType；Question：ask_user_question
    std::string m_prompt;                    // 权限：完整确认文本；Question：题面
    bool m_allowSession = false;             // 仅权限、仅注册表允许的类型为 true
    std::string m_header;                    // Question 可选短标题
    std::vector<CLFQuestionOption> m_options;
    bool m_multiSelect = false;
    bool m_allowFreeText = false;
};

// 稳定 actionType 元数据（唯一注册表）。
struct CLFActionTypeInfo {
    std::string m_id;
    bool m_allowSession = false;
    bool m_windowScoped = false;
};

struct CLFConsentRequest {
    std::string m_actionType;
    std::string m_scope;   // CUA：当前窗口 token；Session 类型：空串
    std::string m_prompt;
};

struct CLFConsentView {
    std::string m_actionType;
    std::string m_scopeDigest;   // 脱敏摘要；Session 类型空
};

const std::vector<CLFActionTypeInfo>& defaultCLFActionTypes();
std::string clfChoiceToString(CLFInteractionChoice choice);
CLFInteractionChoice clfChoiceFromString(const std::string& value);

class CLFConsentManager {
public:
    using UiPrompter = std::function<CLFInteractionResult(const CLFInteractionPrompt&)>;

    explicit CLFConsentManager(std::vector<CLFActionTypeInfo> registry = defaultCLFActionTypes());

    void setUiPrompter(UiPrompter prompter);
    bool hasUiPrompter() const;

    // 所有权限确认的唯一入口：命中已有授权直接放行；否则经 UI 提示，
    // 仅当用户明确选择 AllowSession 且类型可授予/作用域合法/generation 未变才记入。
    CLFInteractionChoice requestPermission(const CLFConsentRequest& request);

    bool isGrantable(const std::string& actionType) const;
    bool isGranted(const std::string& actionType, const std::string& scope = {}) const;
    void clearAll(const std::string& reason = {});
    std::vector<CLFConsentView> listGrants() const;
    std::uint64_t generation() const;

private:
    bool scopeValid(const CLFActionTypeInfo* info, const std::string& scope) const;
    static std::string scopeDigest(const std::string& scope);

    mutable std::mutex m_mutex;
    std::vector<CLFActionTypeInfo> m_registry;
    std::map<std::pair<std::string, std::string>, bool> m_grants;
    std::uint64_t m_generation = 0;
    UiPrompter m_prompter;
};

} // namespace CLF::CLFCore
