#include "CLFCore/CLFConsentManager.hpp"

#include <algorithm>
#include <sstream>

namespace CLF::CLFCore {

std::vector<CLFActionTypeInfo> defaultCLFActionTypesImpl() {
    return {
        {"cua.screenshot", true, true},
        {"cua.click", true, true},
        {"cua.scroll", true, true},
        {"cua.type_text", true, true},
        {"cua.press_key", true, true},
        {"command.dangerous", true, false},
        {"web_fetch.post", true, false},
        {"file.write", false, false},
        {"file.edit", false, false},
        {"command.execute", false, false},
        {"command.background", false, false},
    };
}

const std::vector<CLFActionTypeInfo>& defaultCLFActionTypes() {
    static const std::vector<CLFActionTypeInfo> types = defaultCLFActionTypesImpl();
    return types;
}

std::string clfChoiceToString(CLFInteractionChoice choice) {
    switch (choice) {
    case CLFInteractionChoice::AllowOnce: return "allow_once";
    case CLFInteractionChoice::AllowSession: return "allow_session";
    case CLFInteractionChoice::Deny: return "deny";
    case CLFInteractionChoice::Cancel: return "cancel";
    case CLFInteractionChoice::Timeout: return "timeout";
    case CLFInteractionChoice::Answered: return "answered";
    }
    return "deny";
}

CLFInteractionChoice clfChoiceFromString(const std::string& value) {
    if (value == "allow_once") return CLFInteractionChoice::AllowOnce;
    if (value == "allow_session") return CLFInteractionChoice::AllowSession;
    if (value == "cancel") return CLFInteractionChoice::Cancel;
    if (value == "timeout") return CLFInteractionChoice::Timeout;
    if (value == "answered") return CLFInteractionChoice::Answered;
    return CLFInteractionChoice::Deny;
}

CLFConsentManager::CLFConsentManager(std::vector<CLFActionTypeInfo> registry)
    : m_registry(std::move(registry)) {}

void CLFConsentManager::setUiPrompter(UiPrompter prompter) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_prompter = std::move(prompter);
}

bool CLFConsentManager::hasUiPrompter() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<bool>(m_prompter);
}

std::uint64_t CLFConsentManager::generation() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_generation;
}

bool CLFConsentManager::isGrantable(const std::string& actionType) const {
    for (const auto& info : m_registry)
        if (info.m_id == actionType) return info.m_allowSession;
    return false;
}

bool CLFConsentManager::isGranted(const std::string& actionType, const std::string& scope) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_grants.find({actionType, scope}) != m_grants.end();
}

void CLFConsentManager::clearAll(const std::string&) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_grants.clear();
    ++m_generation;
}

std::string CLFConsentManager::scopeDigest(const std::string& scope) {
    if (scope.empty()) return {};
    const std::size_t h = std::hash<std::string>{}(scope);
    std::ostringstream os;
    os << "窗#" << std::hex << (h & 0xffffffffULL);
    return os.str();
}

std::vector<CLFConsentView> CLFConsentManager::listGrants() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<CLFConsentView> out;
    for (const auto& item : m_grants)
        out.push_back({item.first.first, scopeDigest(item.first.second)});
    return out;
}

bool CLFConsentManager::scopeValid(const CLFActionTypeInfo* info, const std::string& scope) const {
    if (!info || !info->m_allowSession) return false;
    if (info->m_windowScoped) return !scope.empty();
    return scope.empty();
}

CLFInteractionChoice CLFConsentManager::requestPermission(const CLFConsentRequest& request) {
    const CLFActionTypeInfo* info = nullptr;
    for (const auto& item : m_registry) {
        if (item.m_id == request.m_actionType) { info = &item; break; }
    }
    const bool grantable = scopeValid(info, request.m_scope);
    UiPrompter prompter;
    std::uint64_t generationBefore = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (grantable && m_grants.find({request.m_actionType, request.m_scope}) != m_grants.end())
            return CLFInteractionChoice::AllowOnce;
        generationBefore = m_generation;
        prompter = m_prompter;
    }
    if (!prompter) return CLFInteractionChoice::Deny;

    CLFInteractionPrompt prompt;
    prompt.m_question = false;
    prompt.m_actionType = request.m_actionType;
    prompt.m_prompt = request.m_prompt;
    prompt.m_allowSession = grantable;
    const CLFInteractionResult result = prompter(prompt);
    if (result.m_choice == CLFInteractionChoice::AllowSession) {
        if (!grantable) return CLFInteractionChoice::AllowOnce;
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_generation != generationBefore) return CLFInteractionChoice::AllowOnce;
        m_grants[{request.m_actionType, request.m_scope}] = true;
        return CLFInteractionChoice::AllowSession;
    }
    return result.m_choice;
}

} // namespace CLF::CLFCore
