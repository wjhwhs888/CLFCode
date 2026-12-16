// qa_CLFUiPolicy.cpp — UI V0：ui 配置解析（缺省/非法回退/类型过滤）+ 启动显示策略
// 对照《测试-UI界面信息显示优化》v1.0 §2.1 UI-CFG-01..08 的纯配置/决策部分；
// V0 尚无 rich/plain renderer，实际渲染输出不在此文件宣称 PASS。

#include <boost/ut.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CLFCore/CLFArgParser.hpp"
#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFView/CLFUiPolicy.hpp"

using namespace boost::ut;
namespace fs = std::filesystem;

using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFArgParser;
using CLF::CLFCore::CLFConfigLoader;
using CLF::CLFCore::CLFLaunchArgs;
using CLF::CLFCore::CLFUiColorMode;
using CLF::CLFCore::CLFUiConfig;
using CLF::CLFCore::CLFUiRenderMode;
using namespace CLF::CLFView;

namespace {

std::string writeCfg(const std::string& content) {
    static std::atomic<unsigned long long> seq{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path p = fs::temp_directory_path()
        / ("clf_qa_ui_" + std::to_string(stamp) + "_" + std::to_string(seq.fetch_add(1)) + ".json");
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
    f.close();
    return p.string();
}

CLFAgentConfig loadCfg(const std::string& json) {
    const std::string path = writeCfg(json);
    CLFAgentConfig cfg;
    const bool ok = CLFConfigLoader::loadFromFile(path, cfg);
    expect(ok);
    std::error_code ec;
    fs::remove(fs::u8path(path), ec);
    return cfg;
}

CLFUiResolveInput ttyInput() {
    CLFUiResolveInput in;
    in.m_stdinTty = true;
    in.m_stdoutTty = true;
    return in;
}

bool hasWarningContaining(const CLFUiResolution& r, const std::string& needle) {
    for (const auto& w : r.m_warnings) {
        if (w.find(needle) != std::string::npos) return true;
    }
    return false;
}

} // anonymous namespace

const boost::ut::suite<"CLFUiPolicy"> tests = [] {
    "UI-CFG-01：缺 ui 节/空配置 → auto/auto/activity_bar=true/verbose=false 且无诊断"_test = [] {
        const CLFUiConfig d;
        expect(d.m_renderMode == CLFUiRenderMode::Auto);
        expect(d.m_color == CLFUiColorMode::Auto);
        expect(d.m_activityBar);
        expect(!d.m_verbose);
        expect(!d.m_renderModeInvalid);
        expect(!d.m_colorInvalid);

        for (const std::string& json : {
                 std::string(R"({})"),
                 std::string(R"({"chat_completions":{"max_tokens":4321}})"),
                 std::string(R"({"ui":{}})")}) {
            const CLFAgentConfig cfg = loadCfg(json);
            expect(cfg.m_ui.m_renderMode == CLFUiRenderMode::Auto);
            expect(cfg.m_ui.m_color == CLFUiColorMode::Auto);
            expect(cfg.m_ui.m_activityBar);
            expect(!cfg.m_ui.m_verbose);
            expect(!cfg.m_ui.m_renderModeInvalid);
            expect(!cfg.m_ui.m_colorInvalid);
        }
        // 其他配置不受影响
        const CLFAgentConfig other = loadCfg(R"({"chat_completions":{"max_tokens":4321}})");
        expect(other.m_maxTokens == 4321);
    };

    "UI-CFG-02：render_mode/color 非法字符串 → Auto + 各一次 warning"_test = [] {
        const CLFAgentConfig cfg = loadCfg(
            R"({"ui":{"render_mode":"bogus","color":"chartreuse","activity_bar":true,"verbose":false}})");
        expect(cfg.m_ui.m_renderMode == CLFUiRenderMode::Auto);
        expect(cfg.m_ui.m_color == CLFUiColorMode::Auto);
        expect(cfg.m_ui.m_renderModeInvalid);
        expect(cfg.m_ui.m_colorInvalid);

        CLFUiResolveInput in = ttyInput();
        in.m_config = cfg.m_ui;
        const CLFUiResolution r = resolveUi(in);
        expect(r.m_renderMode == CLFUiRenderMode::Rich);   // 回退 auto 后按 TTY 决策
        expect(r.m_warnings.size() == 2_ul);
        expect(hasWarningContaining(r, "ui.render_mode is invalid"));
        expect(hasWarningContaining(r, "ui.color is invalid"));
        // 回退后 Auto 只产生一次无效告警，不再追加 rich/TTY 告警
        expect(!hasWarningContaining(r, "requires an interactive TTY"));

        // 仅 render_mode 非法 → 恰一条
        const CLFAgentConfig onlyMode = loadCfg(R"({"ui":{"render_mode":"bogus"}})");
        CLFUiResolveInput in2 = ttyInput();
        in2.m_config = onlyMode.m_ui;
        expect(resolveUi(in2).m_warnings.size() == 1_ul);
        // 合法值/缺省不产生 warning
        const CLFAgentConfig valid = loadCfg(R"({"ui":{"render_mode":"rich","color":"never"}})");
        CLFUiResolveInput in3 = ttyInput();
        in3.m_config = valid.m_ui;
        expect(resolveUi(in3).m_warnings.empty());
    };

    "UI-CFG-02b：重新加载为合法值后诊断标志清零"_test = [] {
        const std::string path = writeCfg(R"({"ui":{"render_mode":"bogus"}})");
        CLFAgentConfig cfg;
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(cfg.m_ui.m_renderModeInvalid);
        {
            std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
            f << R"({"ui":{"render_mode":"plain"}})";
        }
        expect(CLFConfigLoader::loadFromFile(path, cfg));
        expect(!cfg.m_ui.m_renderModeInvalid);
        expect(cfg.m_ui.m_renderMode == CLFUiRenderMode::Plain);
        std::error_code ec;
        fs::remove(fs::u8path(path), ec);
    };

    "UI-CFG-03：类型不符忽略 / ui 非对象忽略 / 未知字段忽略 / 合法枚举全覆盖"_test = [] {
        const std::string bad[] = {
            R"({"ui":{"render_mode":123}})",
            R"({"ui":{"render_mode":true}})",
            R"({"ui":{"render_mode":null}})",
            R"({"ui":{"render_mode":{"x":"rich"}}})",
            R"({"ui":{"color":123}})",
            R"({"ui":{"color":false}})",
            R"({"ui":{"color":["always"]}})",
            R"({"ui":"rich"})",
            R"({"ui":[]})",
            R"({"ui":true})",
            R"({"ui":null})"
        };
        for (const auto& json : bad) {
            const CLFAgentConfig cfg = loadCfg(json);
            expect(cfg.m_ui.m_renderMode == CLFUiRenderMode::Auto);
            expect(cfg.m_ui.m_color == CLFUiColorMode::Auto);
            expect(cfg.m_ui.m_activityBar);
            expect(!cfg.m_ui.m_verbose);
            expect(!cfg.m_ui.m_renderModeInvalid);
            expect(!cfg.m_ui.m_colorInvalid);
        }

        const CLFAgentConfig boolBad = loadCfg(
            R"({"ui":{"activity_bar":"no","verbose":1,"unknown":null}})");
        expect(boolBad.m_ui.m_activityBar);
        expect(!boolBad.m_ui.m_verbose);

        const CLFAgentConfig unknown = loadCfg(
            R"({"ui":{"render_mode":"legacy","future_field":{"x":1},"color":"always"},"chat_completions":{"max_tokens":77}})");
        expect(unknown.m_ui.m_renderMode == CLFUiRenderMode::Legacy);
        expect(unknown.m_ui.m_color == CLFUiColorMode::Always);
        expect(unknown.m_maxTokens == 77);

        for (const char* m : {"auto", "rich", "plain", "legacy"}) {
            const CLFAgentConfig cfg = loadCfg(std::string("{\"ui\":{\"render_mode\":\"") + m + "\"}}");
            expect(!cfg.m_ui.m_renderModeInvalid);
            expect(std::string(uiRenderModeName(cfg.m_ui.m_renderMode)) == std::string(m));
        }
        for (const char* c : {"auto", "always", "never"}) {
            const CLFAgentConfig cfg = loadCfg(std::string("{\"ui\":{\"color\":\"") + c + "\"}}");
            expect(!cfg.m_ui.m_colorInvalid);
            expect(std::string(uiColorModeName(cfg.m_ui.m_color)) == std::string(c));
        }

        const CLFAgentConfig full = loadCfg(
            R"({"ui":{"render_mode":"rich","color":"always","activity_bar":false,"verbose":true}})");
        expect(full.m_ui.m_renderMode == CLFUiRenderMode::Rich);
        expect(full.m_ui.m_color == CLFUiColorMode::Always);
        expect(!full.m_ui.m_activityBar);
        expect(full.m_ui.m_verbose);
        expect(!full.m_ui.m_renderModeInvalid);
        expect(!full.m_ui.m_colorInvalid);
    };

    "UI-CFG-04：auto 仅 stdin+stdout 均为 TTY → rich，其余 plain"_test = [] {
        struct Row { bool in; bool out; CLFUiRenderMode want; };
        const Row rows[] = {
            {true, true, CLFUiRenderMode::Rich},
            {true, false, CLFUiRenderMode::Plain},
            {false, true, CLFUiRenderMode::Plain},
            {false, false, CLFUiRenderMode::Plain}
        };
        for (const auto& row : rows) {
            CLFUiResolveInput in;
            in.m_stdinTty = row.in;
            in.m_stdoutTty = row.out;
            const CLFUiResolution r = resolveUi(in);
            expect(r.m_renderMode == row.want);
            expect(r.m_warnings.empty());
        }
        // --prompt/--prompt-file（nonInteractive）不进 auto TTY 分支
        CLFUiResolveInput ni = ttyInput();
        ni.m_nonInteractive = true;
        expect(resolveUi(ni).m_renderMode == CLFUiRenderMode::Plain);
    };

    "UI-CFG-05：显式 rich 非 TTY → plain + 恰一次 warn；plain/legacy 按指定"_test = [] {
        CLFUiResolveInput in;
        in.m_config.m_renderMode = CLFUiRenderMode::Rich;
        const CLFUiResolution r = resolveUi(in);
        expect(r.m_renderMode == CLFUiRenderMode::Plain);
        expect(r.m_warnings.size() == 1_ul);
        expect(hasWarningContaining(r, "rich requires an interactive TTY"));
        // 旧 rich 不自动降成 legacy
        expect(r.m_renderMode != CLFUiRenderMode::Legacy);

        in.m_stdoutTty = true;   // 仅 stdout TTY 仍不是交互 TTY
        const CLFUiResolution oneTty = resolveUi(in);
        expect(oneTty.m_renderMode == CLFUiRenderMode::Plain);
        expect(oneTty.m_warnings.size() == 1_ul);

        in.m_stdinTty = true;    // 两者均 TTY → rich
        const CLFUiResolution ok = resolveUi(in);
        expect(ok.m_renderMode == CLFUiRenderMode::Rich);
        expect(ok.m_warnings.empty());

        CLFUiResolveInput plain;
        plain.m_config.m_renderMode = CLFUiRenderMode::Plain;
        expect(resolveUi(plain).m_renderMode == CLFUiRenderMode::Plain);
        expect(resolveUi(plain).m_warnings.empty());

        CLFUiResolveInput legacy;
        legacy.m_stdinTty = true;
        legacy.m_stdoutTty = true;
        legacy.m_config.m_renderMode = CLFUiRenderMode::Legacy;
        expect(resolveUi(legacy).m_renderMode == CLFUiRenderMode::Legacy);
        expect(resolveUi(legacy).m_warnings.empty());

        // 非交互恒 plain，显式 rich/legacy 也不进入 TUI，不误报 TTY 告警
        for (const auto mode : {CLFUiRenderMode::Rich, CLFUiRenderMode::Legacy}) {
            CLFUiResolveInput nin = ttyInput();
            nin.m_nonInteractive = true;
            nin.m_config.m_renderMode = mode;
            const CLFUiResolution nr = resolveUi(nin);
            expect(nr.m_renderMode == CLFUiRenderMode::Plain);
            expect(nr.m_warnings.empty());
        }
    };

    "UI-CFG-06：color auto/always/never × stdout TTY × NO_COLOR 非空/空"_test = [] {
        auto colorOf = [](CLFUiColorMode mode, bool tty, bool env) {
            CLFUiResolveInput in;
            in.m_stdoutTty = tty;
            in.m_stdinTty = true;
            in.m_noColorEnv = env;
            in.m_config.m_color = mode;
            return resolveUi(in).m_colorEnabled;
        };
        // auto：仅 TTY 且无 NO_COLOR
        expect(colorOf(CLFUiColorMode::Auto, true, false));
        expect(!colorOf(CLFUiColorMode::Auto, true, true));
        expect(!colorOf(CLFUiColorMode::Auto, false, false));
        expect(!colorOf(CLFUiColorMode::Auto, false, true));
        // always：允许非 TTY，但 NO_COLOR 始终优先
        expect(colorOf(CLFUiColorMode::Always, false, false));
        expect(colorOf(CLFUiColorMode::Always, true, false));
        expect(!colorOf(CLFUiColorMode::Always, false, true));
        expect(!colorOf(CLFUiColorMode::Always, true, true));
        // never：恒无
        expect(!colorOf(CLFUiColorMode::Never, true, false));
        expect(!colorOf(CLFUiColorMode::Never, false, false));

        // NO_COLOR 空串不抑制；存在且非空才抑制
        expect(!hasNonEmptyNoColorEnv(nullptr));
        expect(!hasNonEmptyNoColorEnv(""));
        expect(hasNonEmptyNoColorEnv("1"));
        expect(hasNonEmptyNoColorEnv(" "));
    };

    "UI-CFG-07：verbose/activity_bar 只影响显示配置，不改变模式决策"_test = [] {
        CLFUiResolveInput in = ttyInput();
        in.m_config.m_verbose = true;
        in.m_config.m_activityBar = false;
        const CLFUiResolution r = resolveUi(in);
        expect(r.m_renderMode == CLFUiRenderMode::Rich);
        expect(in.m_config.m_verbose);
        expect(!in.m_config.m_activityBar);
        // plain/非 TTY 不因 verbose 变为 rich 或产生警告
        CLFUiResolveInput p;
        p.m_config.m_verbose = true;
        p.m_config.m_activityBar = false;
        const CLFUiResolution pr = resolveUi(p);
        expect(pr.m_renderMode == CLFUiRenderMode::Plain);
        expect(pr.m_warnings.empty());
    };

    "UI-CFG-08：--plain/--no-color 覆盖配置；其余显示值保留；解析器识别两 flag"_test = [] {
        CLFUiResolveInput in = ttyInput();
        in.m_config.m_renderMode = CLFUiRenderMode::Rich;
        in.m_config.m_verbose = true;
        in.m_config.m_activityBar = false;
        in.m_config.m_color = CLFUiColorMode::Always;
        in.m_cliPlain = true;
        const CLFUiResolution rp = resolveUi(in);
        expect(rp.m_renderMode == CLFUiRenderMode::Plain);
        expect(rp.m_colorEnabled);      // 未给 --no-color，always 保留
        expect(rp.m_warnings.empty());   // CLI 覆盖配置 rich → 不误报 TTY
        expect(in.m_config.m_verbose);
        expect(!in.m_config.m_activityBar);

        CLFUiResolveInput nc = ttyInput();
        nc.m_config.m_color = CLFUiColorMode::Always;
        nc.m_cliNoColor = true;
        expect(!resolveUi(nc).m_colorEnabled);
        // --no-color 即使 auto + TTY 也关闭
        CLFUiResolveInput na = ttyInput();
        na.m_cliNoColor = true;
        expect(!resolveUi(na).m_colorEnabled);

        char a0[] = "CLFCode";
        char a1[] = "--plain";
        char a2[] = "--no-color";
        char* argv[] = {a0, a1, a2};
        CLFLaunchArgs args;
        expect(CLFArgParser::parse(3, argv, args));
        expect(args.plain);
        expect(args.noColor);
        char* argvDefault[] = {a0};
        CLFLaunchArgs defaults;
        expect(CLFArgParser::parse(1, argvDefault, defaults));
        expect(!defaults.plain);
        expect(!defaults.noColor);
    };

    "UI-CFG-09（纯决策部分）：非交互 --prompt/管道 → plain 且无色 即使 always+TTY"_test = [] {
        for (const bool inTty : {true, false}) {
            CLFUiResolveInput in;
            in.m_nonInteractive = true;
            in.m_stdinTty = inTty;
            in.m_stdoutTty = inTty;
            in.m_config.m_color = CLFUiColorMode::Always;
            const CLFUiResolution r = resolveUi(in);
            expect(r.m_renderMode == CLFUiRenderMode::Plain);
            expect(!r.m_colorEnabled);
            expect(r.m_warnings.empty());
        }
    };

    "V0 名称辅助：枚举→稳定字符串（日志/诊断）"_test = [] {
        expect(std::string(uiRenderModeName(CLFUiRenderMode::Auto)) == "auto");
        expect(std::string(uiRenderModeName(CLFUiRenderMode::Rich)) == "rich");
        expect(std::string(uiRenderModeName(CLFUiRenderMode::Plain)) == "plain");
        expect(std::string(uiRenderModeName(CLFUiRenderMode::Legacy)) == "legacy");
        expect(std::string(uiColorModeName(CLFUiColorMode::Auto)) == "auto");
        expect(std::string(uiColorModeName(CLFUiColorMode::Always)) == "always");
        expect(std::string(uiColorModeName(CLFUiColorMode::Never)) == "never");
    };
};

int main() {}
