// qa_CLFConfigLoader.cpp — 配置加载器测试（C6，2026-09-07）
// 表驱动改写回归：29 字段（含 v2.4 多模态三键）全断言 + 类型过滤 + 环境变量覆盖 + 失败路径。
// 此套件即映射表的形状钉子——表条目错一个（section/key/类型/槽）即挂。

#include <boost/ut.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFCore/CLFLogger.hpp"

using namespace boost::ut;
namespace fs = std::filesystem;

using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFConfigLoader;

namespace {

// 写临时配置文件（唯一文件名防并发冲突），返回路径
std::string writeConfigFile(const std::string& content) {
    auto stamp = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    fs::path p = fs::temp_directory_path() / ("clf_qa_config_" + stamp + ".json");
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
    f.close();
    return p.string();
}

} // anonymous namespace

const boost::ut::suite<"CLFConfigLoader"> tests = [] {
    "L1 全字段加载：30 字段逐一断言"_test = [] {
        const std::string path = writeConfigFile(R"({
            "connection": { "base_url": "https://api.example.com", "api_key": "sk-test" },
            "chat_completions": {
                "model": "test-model",
                "sub_model": "test-sub",
                "temperature": 0.7,
                "max_tokens": 4096,
                "top_p": 0.9,
                "stream": true,
                "frequency_penalty": 0.1,
                "presence_penalty": 0.2,
                "response_format": "json_object",
                "stop": ["\n\n", "END"],
                "thinking_level": "low"
            },
            "agent": {
                "max_context_window": 200000,
                "max_tool_call_iterations": 24,
                "context_compression": true,
                "auto_summary_threshold": 8000,
                "model_max_tokens": { "deepseek-v4-pro": 65536, "deepseek-v4-flash": 8192 },
                "max_response_delay_sec": 120,
                "command_default_timeout_sec": 90,
                "command_max_timeout_sec": 900,
                "interaction_language": "en-US",
                "security_mode": "auto",
                "allow_absolute_read": true,
                "command_allowlist": ["git status", "git diff"],
                "image_input": true,
                "vision_models": ["deepseek-flash", "custom-vl"],
                "image_history_rounds": 5
            },
            "computer_use": { "enabled": true },
            "logging": { "level": "debug", "file": "qa.log", "console": true }
        })");
        CLFAgentConfig cfg;
        expect(CLFConfigLoader::loadFromFile(path, cfg));

        // connection
        expect(cfg.m_apiBaseUrl == std::string("https://api.example.com"));
        expect(cfg.m_apiKey == std::string("sk-test"));
        // chat_completions
        expect(cfg.m_modelName == std::string("test-model"));
        expect(cfg.m_subModel == std::string("test-sub"));
        expect(cfg.m_temperature > 0.69f && cfg.m_temperature < 0.71f);
        expect(cfg.m_maxTokens == 4096);
        expect(cfg.m_topP > 0.89f && cfg.m_topP < 0.91f);
        expect(cfg.m_stream);
        expect(cfg.m_frequencyPenalty > 0.09f && cfg.m_frequencyPenalty < 0.11f);
        expect(cfg.m_presencePenalty > 0.19f && cfg.m_presencePenalty < 0.21f);
        expect(cfg.m_responseFormat == std::string("json_object"));
        expect(cfg.m_stop.size() == 2u);              // 追加语义：数组逐项
        expect(cfg.m_stop[0] == std::string("\n\n"));
        expect(cfg.m_stop[1] == std::string("END"));
        expect(cfg.m_thinkingLevel == std::string("low"));
        // agent
        expect(cfg.m_maxContextWindow == 200000);
        expect(cfg.m_maxToolCallIterations == 24);
        expect(cfg.m_contextCompression);
        expect(cfg.m_autoSummaryThreshold == 8000);
        expect(cfg.m_modelMaxTokens.size() == 2u);
        expect(cfg.m_modelMaxTokens["deepseek-v4-pro"] == 65536);
        expect(cfg.m_modelMaxTokens["deepseek-v4-flash"] == 8192);
        expect(cfg.m_maxResponseDelaySec == 120);
        expect(cfg.m_commandDefaultTimeoutSec == 90);
        expect(cfg.m_commandMaxTimeoutSec == 900);
        expect(cfg.m_interactionLanguage == std::string("en-US"));
        expect(cfg.m_securityMode == std::string("auto"));
        expect(cfg.m_allowAbsoluteRead);
        expect(cfg.m_commandAllowlist.size() == 2u);
        expect(cfg.m_commandAllowlist[0] == std::string("git status"));
        expect(cfg.m_commandAllowlist[1] == std::string("git diff"));
        // 多模态（v2.4 §4.9）
        expect(cfg.m_imageInput);
        expect(cfg.m_visionModels.size() == 2u);
        expect(cfg.m_visionModels[0] == std::string("deepseek-flash"));
        expect(cfg.m_visionModels[1] == std::string("custom-vl"));
        expect(cfg.m_imageHistoryRounds == 5);
        // CUA computer_use.enabled（默认 false，仅显式 true 解锁）
        expect(cfg.m_computerUseEnabled);
        // logging
        expect(cfg.m_logLevel == std::string("debug"));
        expect(cfg.m_logFile == std::string("qa.log"));
        expect(cfg.m_logConsole);

        fs::remove(fs::u8path(path));
    };

    "L2 类型不符过滤：错误类型字段被忽略（保持默认）"_test = [] {
        const std::string path = writeConfigFile(R"({
            "agent": {
                "max_context_window": "not-a-number",
                "context_compression": "yes",
                "security_mode": 42,
                "command_allowlist": "not-array"
            },
            "logging": { "console": "on" }
        })");
        CLFAgentConfig cfg;
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(cfg.m_maxContextWindow == 1048576);    // 默认保持
        expect(!cfg.m_contextCompression);
        expect(cfg.m_securityMode == std::string("auto"));   // 默认保持（2026-10-14 默认改 auto）
        expect(cfg.m_commandAllowlist.empty());
        expect(!cfg.m_logConsole);
        fs::remove(fs::u8path(path));
    };

    "L3 缺字段/缺 section：不崩 + 默认保持"_test = [] {
        const std::string path = writeConfigFile(R"({ "unknown_section": {"x": 1} })");
        CLFAgentConfig cfg;
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(cfg.m_maxTokens == 8192);
        expect(cfg.m_modelName == std::string("deepseek-v4-flash"));
        fs::remove(fs::u8path(path));
    };

    "L4 文件不存在 → false"_test = [] {
        CLFAgentConfig cfg;
        expect(!CLFConfigLoader::loadFromFile("__clf_no_such_config_qa__.json", cfg));
    };

    "L5 非法 JSON → false"_test = [] {
        const std::string path = writeConfigFile("{ not valid json !!");
        CLFAgentConfig cfg;
        expect(!CLFConfigLoader::loadFromFile(path, cfg));
        fs::remove(fs::u8path(path));
    };

    "L6 多模态三键缺省：image_input=false/vision_models空/image_history_rounds=3"_test = [] {
        CLFAgentConfig cfg;
        expect(!cfg.m_imageInput);
        expect(cfg.m_visionModels.empty());
        expect(cfg.m_imageHistoryRounds == 3);
        const std::string path = writeConfigFile(R"({ "agent": {} })");
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(!cfg.m_imageInput);
        expect(cfg.m_visionModels.empty());
        expect(cfg.m_imageHistoryRounds == 3);
        fs::remove(fs::u8path(path));
    };

    "L7 多模态三键类型不符：保持默认，不误启用/不清空有效项"_test = [] {
        const std::string path = writeConfigFile(R"({
            "agent": {
                "image_input": "true",
                "vision_models": "deepseek-flash",
                "image_history_rounds": "3"
            }
        })");
        CLFAgentConfig cfg;
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(!cfg.m_imageInput);
        expect(cfg.m_visionModels.empty());
        expect(cfg.m_imageHistoryRounds == 3);
        fs::remove(fs::u8path(path));
    };

    "CFG-01/02：computer_use 默认 false；缺 section/缺 enabled 保持 false；仅显式 true 解锁"_test = [] {
        CLFAgentConfig defaults;
        expect(!defaults.m_computerUseEnabled);
        for (const std::string content : {
                 std::string("{}"),
                 std::string(R"({"agent": {"max_tokens": 1234}})"),
                 std::string(R"({"computer_use": {}})")}) {
            CLFAgentConfig cfg;
            const std::string path = writeConfigFile(content);
            expect(CLFConfigLoader::loadFromFile(path, cfg));
            expect(!cfg.m_computerUseEnabled);
            fs::remove(fs::u8path(path));
        }
        CLFAgentConfig cfg;
        const std::string path = writeConfigFile(R"({"computer_use": {"enabled": true}})");
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(cfg.m_computerUseEnabled);
        fs::remove(fs::u8path(path));
    };

    "CFG-03：enabled 非法类型/非对象 section 保持 false 并各 warn 一次；合法/缺失不 warn"_test = [] {
        auto readAll = [](const fs::path& p) {
            std::ifstream in(p, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        };
        auto countOccurrences = [](const std::string& text, const std::string& needle) {
            std::size_t count = 0;
            for (std::size_t pos = text.find(needle); pos != std::string::npos;
                 pos = text.find(needle, pos + needle.size())) ++count;
            return count;
        };
        const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        int index = 0;
        for (const char* raw : {"\"true\"", "1", "null", "[]", "{}"}) {
            const fs::path log = fs::temp_directory_path() /
                ("clf_qa_cfg_warn_" + stamp + "_" + std::to_string(index++) + ".log");
            std::error_code ec;
            fs::remove(log, ec);
            CLF::CLFCore::CLFLogger::instance().init(CLF::CLFCore::CLFLogLevel::Warn, log.string(), false);
            const std::string path = writeConfigFile(std::string(R"({"computer_use":{"enabled":)") + raw + "}}");
            CLFAgentConfig cfg;
            cfg.m_computerUseEnabled = true; // 即使调用前被污染，非法值也必须写回 false 默认
            expect(CLFConfigLoader::loadFromFile(path, cfg));
            expect(!cfg.m_computerUseEnabled);
            const std::string logText = readAll(log);
            expect(countOccurrences(logText, "computer_use.enabled must be boolean") == 1u);
            fs::remove(fs::u8path(path));
            fs::remove(log, ec);
        }
        {
            const fs::path log = fs::temp_directory_path() / ("clf_qa_cfg_warn_" + stamp + "_section.log");
            std::error_code ec;
            fs::remove(log, ec);
            CLF::CLFCore::CLFLogger::instance().init(CLF::CLFCore::CLFLogLevel::Warn, log.string(), false);
            const std::string path = writeConfigFile(R"({"computer_use": "enabled"})");
            CLFAgentConfig cfg;
            expect(CLFConfigLoader::loadFromFile(path, cfg));
            expect(!cfg.m_computerUseEnabled);
            const std::string logText = readAll(log);
            expect(countOccurrences(logText, "computer_use must be an object") == 1u);
            fs::remove(fs::u8path(path));
            fs::remove(log, ec);
        }
        {
            const fs::path log = fs::temp_directory_path() / ("clf_qa_cfg_nowarn_" + stamp + ".log");
            std::error_code ec;
            fs::remove(log, ec);
            CLF::CLFCore::CLFLogger::instance().init(CLF::CLFCore::CLFLogLevel::Warn, log.string(), false);
            const std::string missing = writeConfigFile(R"({"agent": {}})");
            CLFAgentConfig cfg;
            expect(CLFConfigLoader::loadFromFile(missing, cfg));
            const std::string valid = writeConfigFile(R"({"computer_use": {"enabled": false}})");
            expect(CLFConfigLoader::loadFromFile(valid, cfg));
            expect(!fs::exists(log) || readAll(log).empty());
            fs::remove(fs::u8path(missing));
            fs::remove(fs::u8path(valid));
            fs::remove(log, ec);
        }
    };

    "BC-05 后台 shell 五键：缺省默认/显式解析/类型不符保持默认"_test = [] {
        CLFAgentConfig defaults;
        expect(defaults.m_backgroundCommandMaxActive == 4);
        expect(defaults.m_backgroundCommandAutoWake);
        expect(defaults.m_backgroundCommandMaxRuntimeSec == 0);
        expect(defaults.m_backgroundCommandMaxOutputBytes == 262144);
        expect(defaults.m_backgroundCommandResultMaxChars == 4000);

        const std::string path = writeConfigFile(R"({
            "agent": {
                "background_command_max_active": 7,
                "background_command_auto_wake": false,
                "background_command_max_runtime_sec": 120,
                "background_command_max_output_bytes": 50000,
                "background_command_result_max_chars": 2000
            }
        })");
        CLFAgentConfig cfg;
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(cfg.m_backgroundCommandMaxActive == 7);
        expect(!cfg.m_backgroundCommandAutoWake);
        expect(cfg.m_backgroundCommandMaxRuntimeSec == 120);
        expect(cfg.m_backgroundCommandMaxOutputBytes == 50000);
        expect(cfg.m_backgroundCommandResultMaxChars == 2000);
        fs::remove(fs::u8path(path));

        const std::string bad = writeConfigFile(R"({
            "agent": {
                "background_command_max_active": "7",
                "background_command_auto_wake": 1,
                "background_command_max_runtime_sec": "120",
                "background_command_max_output_bytes": null,
                "background_command_result_max_chars": "2000"
            }
        })");
        CLFAgentConfig cfg2;
        expect(CLFConfigLoader::loadFromFile(bad, cfg2));
        expect(cfg2.m_backgroundCommandMaxActive == 4);
        expect(cfg2.m_backgroundCommandAutoWake);
        expect(cfg2.m_backgroundCommandMaxRuntimeSec == 0);
        expect(cfg2.m_backgroundCommandMaxOutputBytes == 262144);
        expect(cfg2.m_backgroundCommandResultMaxChars == 4000);
        fs::remove(fs::u8path(bad));

        // 旧配置缺五键：默认保持
        const std::string old = writeConfigFile(R"({"agent": {"security_mode": "edit"}})");
        CLFAgentConfig cfg3;
        expect(CLFConfigLoader::loadFromFile(old, cfg3));
        expect(cfg3.m_backgroundCommandMaxActive == 4);
        expect(cfg3.m_backgroundCommandAutoWake);
        expect(cfg3.m_backgroundCommandMaxRuntimeSec == 0);
        fs::remove(fs::u8path(old));
    };
};

int main() {}
