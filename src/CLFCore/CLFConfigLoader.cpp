// CLFConfigLoader.cpp — Agent 配置加载器实现

#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFCore/CLFLogger.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "CLFTypes/CLFPlatform.hpp"   // 平台层收敛（2026-09-23）：executableDir 原语

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace CLF::CLFCore {

namespace {

// ============================================================================
// C6（2026-09-07）表驱动配置映射（P1-15）：{section, key, 类型, 目标槽} 静态表
// 替代 30+ if(contains) 样板——新配置项 = CLFAgentConfig 加字段 + 下表加一行。
// 成员指针为编译期常量（POD 平凡结构，无静态构造/析构问题）。
// 类型枚举的读取语义（行为保真，逐条对照原内联代码）：
//   String/Int/Float/Bool：is_<type> 过滤后赋值
//   StringListAppend：数组逐项追加（stop——原语义不清空）
//   StringListReplace：清空后逐项追加（command_allowlist——原语义 clear 先行）
//   IntMap：对象逐键 is_number 过滤（model_max_tokens）
// ============================================================================

enum class ConfigFieldType { String, Int, Float, Bool, StringListAppend, StringListReplace, IntMap };

struct ConfigField {
    const char* section;
    const char* key;
    ConfigFieldType type;
    // 目标槽（按 type 仅填一个；其余保持默认 nullptr）
    std::string CLFAgentConfig::* strField = nullptr;
    int    CLFAgentConfig::* intField = nullptr;
    float  CLFAgentConfig::* floatField = nullptr;
    bool   CLFAgentConfig::* boolField = nullptr;
    std::vector<std::string> CLFAgentConfig::* listField = nullptr;
    std::map<std::string, int> CLFAgentConfig::* mapField = nullptr;
};

constexpr ConfigField kConfigFields[] = {
    // —— connection（连接认证）——
    {"connection", "base_url", ConfigFieldType::String, &CLFAgentConfig::m_apiBaseUrl},
    {"connection", "api_key",  ConfigFieldType::String, &CLFAgentConfig::m_apiKey},
    // —— chat_completions（对齐 DeepSeek API 参数）——
    {"chat_completions", "model",             ConfigFieldType::String, &CLFAgentConfig::m_modelName},
    {"chat_completions", "sub_model",         ConfigFieldType::String, &CLFAgentConfig::m_subModel},
    {"chat_completions", "temperature",       ConfigFieldType::Float, nullptr, nullptr, &CLFAgentConfig::m_temperature},
    {"chat_completions", "max_tokens",        ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_maxTokens},
    {"chat_completions", "top_p",             ConfigFieldType::Float, nullptr, nullptr, &CLFAgentConfig::m_topP},
    {"chat_completions", "stream",            ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_stream},
    {"chat_completions", "frequency_penalty", ConfigFieldType::Float, nullptr, nullptr, &CLFAgentConfig::m_frequencyPenalty},
    {"chat_completions", "presence_penalty",  ConfigFieldType::Float, nullptr, nullptr, &CLFAgentConfig::m_presencePenalty},
    {"chat_completions", "response_format",   ConfigFieldType::String, &CLFAgentConfig::m_responseFormat},
    {"chat_completions", "stop",              ConfigFieldType::StringListAppend, nullptr, nullptr, nullptr, nullptr, &CLFAgentConfig::m_stop},
    {"chat_completions", "thinking_level",    ConfigFieldType::String, &CLFAgentConfig::m_thinkingLevel},
    // —— agent（Agent 行为参数）——
    {"agent", "max_context_window",       ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_maxContextWindow},
    {"agent", "max_tool_call_iterations", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_maxToolCallIterations},
    {"agent", "max_parallel_tool_calls", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_maxParallelToolCalls},
    {"agent", "context_compression",      ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_contextCompression},
    {"agent", "auto_summary_threshold",   ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_autoSummaryThreshold},
    {"agent", "model_max_tokens",         ConfigFieldType::IntMap, nullptr, nullptr, nullptr, nullptr, nullptr, &CLFAgentConfig::m_modelMaxTokens},
    {"agent", "max_response_delay_sec",   ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_maxResponseDelaySec},
    {"agent", "command_default_timeout_sec", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_commandDefaultTimeoutSec},
    {"agent", "command_max_timeout_sec",     ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_commandMaxTimeoutSec},
    {"agent", "interaction_language",     ConfigFieldType::String, &CLFAgentConfig::m_interactionLanguage},
    {"agent", "security_mode",            ConfigFieldType::String, &CLFAgentConfig::m_securityMode},
    {"agent", "allow_absolute_read",      ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_allowAbsoluteRead},
    {"agent", "command_allowlist",        ConfigFieldType::StringListReplace, nullptr, nullptr, nullptr, nullptr, &CLFAgentConfig::m_commandAllowlist},
    // —— 多模态（v2.4 §4.9）——
    {"agent", "image_input",              ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_imageInput},
    {"agent", "vision_models",            ConfigFieldType::StringListReplace, nullptr, nullptr, nullptr, nullptr, &CLFAgentConfig::m_visionModels},
    {"agent", "image_history_rounds",     ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_imageHistoryRounds},
    // —— CUA 电脑自动操作（设计 v1.1 §八）——
    {"computer_use", "enabled",           ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_computerUseEnabled},
    // —— B 后台 shell（设计-共享异步任务底座与后台 shell §七）——
    {"agent", "background_command_max_active",      ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_backgroundCommandMaxActive},
    {"agent", "background_command_auto_wake",       ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_backgroundCommandAutoWake},
    {"agent", "background_command_max_runtime_sec", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_backgroundCommandMaxRuntimeSec},
    {"agent", "background_command_max_output_bytes", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_backgroundCommandMaxOutputBytes},
    {"agent", "background_command_result_max_chars", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_backgroundCommandResultMaxChars},
    // —— subagent（设计 v3 §3.5 / S7）——
    {"agent", "subagent_max_active",      ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_subagentMaxActive},
    {"agent", "subagent_max_depth",       ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_subagentMaxDepth},
    {"agent", "subagent_auto_wake",       ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_subagentAutoWake},
    {"agent", "subagent_result_max_chars", ConfigFieldType::Int, nullptr, &CLFAgentConfig::m_subagentResultMaxChars},
    // —— logging（日志配置）——
    {"logging", "level",   ConfigFieldType::String, &CLFAgentConfig::m_logLevel},
    {"logging", "file",    ConfigFieldType::String, &CLFAgentConfig::m_logFile},
    {"logging", "console", ConfigFieldType::Bool, nullptr, nullptr, nullptr, &CLFAgentConfig::m_logConsole},
};

void warnInvalidComputerUseConfig(const json& cfg, CLFAgentConfig& outConfig) {
    auto section = cfg.find("computer_use");
    if (section == cfg.end()) return;
    if (!section->is_object()) {
        outConfig.m_computerUseEnabled = false;
        CLFLogger::instance().warn("ConfigLoader: computer_use must be an object; using disabled");
        return;
    }
    auto enabled = section->find("enabled");
    if (enabled == section->end() || enabled->is_boolean()) return;
    outConfig.m_computerUseEnabled = false;
    CLFLogger::instance().warn("ConfigLoader: computer_use.enabled must be boolean; using false");
}

// 表驱动应用：单循环替代 30+ if(contains)；类型过滤语义与原内联逐条保真
void applyConfigFields(const json& cfg, CLFAgentConfig& outConfig) {
    for (const auto& f : kConfigFields) {
        auto secIt = cfg.find(f.section);
        if (secIt == cfg.end() || !secIt->is_object()) continue;
        auto valIt = secIt->find(f.key);
        if (valIt == secIt->end()) continue;
        const auto& v = *valIt;
        switch (f.type) {
        case ConfigFieldType::String:
            if (v.is_string()) outConfig.*(f.strField) = v.get<std::string>();
            break;
        case ConfigFieldType::Int:
            if (v.is_number()) outConfig.*(f.intField) = v.get<int>();
            break;
        case ConfigFieldType::Float:
            if (v.is_number()) outConfig.*(f.floatField) = v.get<float>();
            break;
        case ConfigFieldType::Bool:
            if (v.is_boolean()) outConfig.*(f.boolField) = v.get<bool>();
            break;
        case ConfigFieldType::StringListAppend:
            if (v.is_array())
                for (const auto& item : v)
                    if (item.is_string())
                        (outConfig.*(f.listField)).push_back(item.get<std::string>());
            break;
        case ConfigFieldType::StringListReplace: {
            if (!v.is_array()) break;
            auto& list = outConfig.*(f.listField);
            list.clear();
            for (const auto& item : v)
                if (item.is_string()) list.push_back(item.get<std::string>());
            break;
        }
        case ConfigFieldType::IntMap:
            if (v.is_object())
                for (auto it = v.begin(); it != v.end(); ++it)
                    if (it.value().is_number())
                        (outConfig.*(f.mapField))[it.key()] = it.value().get<int>();
            break;
        }
    }
}

// UI 显示节（设计-UI界面信息显示优化 v1.2 §6.2/§13.7）：
//   - 缺 ui 节 / 缺字段：保留 CLFUiConfig 默认值（auto/auto/true/false）
//   - 字符串枚举非法：回退 Auto，并置诊断标志（启动后 logger 恰一次 warn）
//   - 类型不符（枚举非字符串、bool 非布尔、ui 非对象）：按既有 loader 规则忽略
//   - 未知字段忽略
// 诊断标志只在加载时写；纯策略函数见 CLFView/CLFUiPolicy。
void parseUiConfig(const json& cfg, CLFUiConfig& ui) {
    ui.m_renderModeInvalid = false;
    ui.m_colorInvalid = false;
    auto section = cfg.find("ui");
    if (section == cfg.end() || !section->is_object()) return;

    auto renderIt = section->find("render_mode");
    if (renderIt != section->end() && renderIt->is_string()) {
        const std::string v = renderIt->get<std::string>();
        if (v == "auto")        ui.m_renderMode = CLFUiRenderMode::Auto;
        else if (v == "rich")   ui.m_renderMode = CLFUiRenderMode::Rich;
        else if (v == "plain")  ui.m_renderMode = CLFUiRenderMode::Plain;
        else if (v == "legacy") ui.m_renderMode = CLFUiRenderMode::Legacy;
        else {
            ui.m_renderMode = CLFUiRenderMode::Auto;
            ui.m_renderModeInvalid = true;
        }
    }

    auto colorIt = section->find("color");
    if (colorIt != section->end() && colorIt->is_string()) {
        const std::string v = colorIt->get<std::string>();
        if (v == "auto")        ui.m_color = CLFUiColorMode::Auto;
        else if (v == "always") ui.m_color = CLFUiColorMode::Always;
        else if (v == "never")  ui.m_color = CLFUiColorMode::Never;
        else {
            ui.m_color = CLFUiColorMode::Auto;
            ui.m_colorInvalid = true;
        }
    }

    auto barIt = section->find("activity_bar");
    if (barIt != section->end() && barIt->is_boolean()) {
        ui.m_activityBar = barIt->get<bool>();
    }
    auto verboseIt = section->find("verbose");
    if (verboseIt != section->end() && verboseIt->is_boolean()) {
        ui.m_verbose = verboseIt->get<bool>();
    }
}

} // anonymous namespace

std::string CLFConfigLoader::s_projectRoot;
bool        CLFConfigLoader::s_allowAbsoluteRead = false;
int         CLFConfigLoader::s_commandDefaultTimeoutSec = 120;
int         CLFConfigLoader::s_commandMaxTimeoutSec     = 600;

std::string CLFConfigLoader::findProjectRoot() {
    if (!s_projectRoot.empty()) return s_projectRoot;

    // 1. 获取可执行文件所在目录（平台层收敛 2026-09-23：原 GetModuleFileNameW
    // /readlink 双实现合一 → CLFPlatform::executableDir；失败回落 current_path）
    const std::string exeDir = CLFPlatform::executableDir();

    // 2. 从 exe 目录向上查找 CMakeLists.txt（开发环境：项目根目录）
    // u8path 构造：exeDir 为 UTF-8 窄字符，按 ANSI 代码页构造 path 会乱码
    fs::path dir = exeDir.empty() ? fs::current_path() : fs::u8path(exeDir);
    while (!dir.empty() && dir != dir.root_path()) {
        if (fs::exists(dir / "CMakeLists.txt")) {
            s_projectRoot = dir.u8string();
            return s_projectRoot;
        }
        dir = dir.parent_path();
    }

    // 3. 从 exe 目录向上查找 config/agent_settings.json（独立安装场景）
    dir = exeDir.empty() ? fs::current_path() : fs::u8path(exeDir);
    while (!dir.empty() && dir != dir.root_path()) {
        if (fs::exists(dir / "config" / "agent_settings.json")) {
            s_projectRoot = dir.u8string();
            return s_projectRoot;
        }
        dir = dir.parent_path();
    }

    // 4. 找不到则回退到 CWD
    s_projectRoot = fs::current_path().u8string();
    return s_projectRoot;
}

std::string CLFConfigLoader::resolvePath(const std::string& relativePath) {
    if (s_projectRoot.empty()) findProjectRoot();
    return s_projectRoot + "/" + relativePath;
}

std::string CLFConfigLoader::getWorkingDir() {
    return fs::current_path().u8string();
}

std::string CLFConfigLoader::readVersionFile() {
    std::error_code ec;
    const std::string verPath = resolvePath("VERSION");
    if (!fs::exists(verPath, ec)) return "unknown";
    std::ifstream f(verPath);
    std::string v;
    std::getline(f, v);   // 打不开/空文件 → v 空串（与 printVersion 现状空行语义一致）
    return v;
}

bool CLFConfigLoader::loadFromFile(const std::string& configPath, CLFAgentConfig& outConfig) {
    std::ifstream file(fs::u8path(configPath));
    if (!file.is_open()) {
        return false;
    }

    try {
        json cfg = json::parse(file);
        applyConfigFields(cfg, outConfig);   // C6：表驱动应用（含 v2.4 多模态三键）
        parseUiConfig(cfg, outConfig.m_ui);   // UI 显示节（设计 v1.2 §6.2/§13.7）
        warnInvalidComputerUseConfig(cfg, outConfig);
        return true;
    } catch (const json::exception& e) {
        CLFLogger::instance().error(std::string("ConfigLoader JSON parse error: ") + e.what());
        return false;
    }
}

bool CLFConfigLoader::loadFromFileWithEnv(const std::string& configPath, CLFAgentConfig& outConfig) {
    bool fileOk = loadFromFile(configPath, outConfig);

    // 环境变量覆盖（优先级高于配置文件）
    const char* envApiKey = std::getenv("CLF_API_KEY");
    if (envApiKey && envApiKey[0] != '\0') {
        outConfig.m_apiKey = envApiKey;
    }

    const char* envBaseUrl = std::getenv("CLF_API_BASE_URL");
    if (envBaseUrl && envBaseUrl[0] != '\0') {
        outConfig.m_apiBaseUrl = envBaseUrl;
    }

    const char* envModel = std::getenv("CLF_MODEL");
    if (envModel && envModel[0] != '\0') {
        outConfig.m_modelName = envModel;
    }

    // 2.2b：缓存 allow_absolute_read（宿主级配置键的取值通道——CLFHostApiImpl::
    // config 经此供插件读取；getWorkingDir 同款"静态缓存"先例）
    s_allowAbsoluteRead = outConfig.m_allowAbsoluteRead;
    // 命令执行超时（2026-09-23 命令执行层 §10.2）：同款静态缓存——插件 init
    // 经 host->config 读取（CLFCommandPlugin 成员缓存，不在每次 callTool 查询）
    s_commandDefaultTimeoutSec = outConfig.m_commandDefaultTimeoutSec;
    s_commandMaxTimeoutSec     = outConfig.m_commandMaxTimeoutSec;

    return fileOk;
}

bool CLFConfigLoader::allowAbsoluteRead() {
    return s_allowAbsoluteRead;
}

int CLFConfigLoader::commandDefaultTimeoutSec() {
    return s_commandDefaultTimeoutSec;
}

int CLFConfigLoader::commandMaxTimeoutSec() {
    return s_commandMaxTimeoutSec;
}

} // namespace CLF::CLFCore
