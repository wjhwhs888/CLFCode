#include <filesystem>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFCore/CLFComputerUseClientBackend.hpp"
#include "CLFCore/CLFComputerUseManager.hpp"
#include "CLFCore/CLFArgParser.hpp"
#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFTypes/CLFPlatform.hpp"   // 平台层收敛（2026-09-23）：initConsoleEncoding 原语
#include "CLFTypes/CLFEventBus.hpp"
#include "CLFCore/CLFFileServiceProxy.hpp"   // 2.2b
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFPluginManager.hpp"      // 2.2b
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFSessionWriter.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFSubagentManager.hpp"
#include "CLFView/CLFUiPolicy.hpp"
#include "CLFTUI/CLFRepl.hpp"
#include "CLFTUI/CLFTerminal.hpp"
#include "CLFTools/CLFBuiltinTools.hpp"
#include "CLFTools/CLFBackgroundShellTool.hpp"
#include "CLFTools/CLFComputerUseTools.hpp"
#include "CLFTools/CLFSubagentChild.hpp"

namespace {

void printHelp() {
    std::cout << "CLFCode — CLI Agent Framework for Code\n\n"
              << "Usage: CLFCode [options]\n\n"
              << "Options:\n"
              << "  --help, -h            Show this help\n"
              << "  --version, -v         Show version\n"
              << "  --config <path>       Config file path\n"
              << "  --project-root <path> Workspace root directory\n"
              << "  --prompt <text>       Non-interactive mode, single prompt\n"
              << "  --prompt-file <path>  Read prompt from file (non-interactive)\n"
              << "  --allow-write         Allow write/exec in non-interactive mode\n"
              << "  --record              Persist session and drain subagent notices (non-interactive)\n";
}

void printVersion() {
    // 版本读取统一走 CLFConfigLoader::readVersionFile 三态契约（启动横幅批次，
    // 2026-09-22）：不存在→"unknown"；打不开→空行（原 is_open 缺陷随契约
    // 自然消失）；正常→首行。输出形制与改前逐字节一致。
    std::cout << CLF::CLFCore::CLFConfigLoader::readVersionFile() << std::endl;
}

} // anonymous namespace

int main(int argc, char* argv[]) {
    // 控制台编码初始化（平台层收敛 2026-09-23 → CLFPlatform::initConsoleEncoding：
    // UTF-8 代码页——stdin 接收 UTF-8 输入、stdout 输出 UTF-8；GetACP 不变，
    // 仅影响控制台 I/O，08-31 编码修复结论）
    CLF::CLFCore::CLFPlatform::initConsoleEncoding();

    // C: 全局 terminate 兜底——任何线程的未处理异常在触发 std::terminate 前留痕。
    //     默认行为（abort，退出码 3）保持不变，但日志可定位；handler 保持极简
    //     （运行在异常线程上）。先写 stderr（无锁、立即可见），再写日志文件
    //     （CLFLogger 每行 flush，abort 前已落盘；若日志互斥锁被异常线程持有导致
    //     死锁，cerr 已先行输出，进程仍按 abort 语义退出）。
    std::set_terminate([]() {
        std::cerr << "[Terminate] unhandled exception in thread — process aborting"
                  << std::endl;
        try {
            CLF::CLFCore::CLFLogger::instance().error(
                "[Terminate] unhandled exception in thread — process aborting");
        } catch (...) {}
        std::abort();
    });

    // 0. 解析 CLI 参数
    CLF::CLFCore::CLFLaunchArgs args;
    if (!CLF::CLFCore::CLFArgParser::parse(argc, argv, args)) {
        return 1;
    }
    if (args.showHelp)    { printHelp();    return 0; }
    if (args.showVersion) { printVersion(); return 0; }

    // 1. 加载配置
    CLF::CLFCore::CLFAgentConfig config;
    std::string projectRoot = args.projectRoot.empty()
        ? CLF::CLFCore::CLFConfigLoader::findProjectRoot()
        : args.projectRoot;
    if (!args.projectRoot.empty()) {
        // --project-root 声明的是 Workspace root：相对路径文件工具/命令执行使用
        // std::filesystem::current_path 作为工作区，必须真实切换进程 cwd；
        // 仅用于日志/历史路径拼接会让 write_file 等误写启动目录（LIVE 实抓）。
        std::error_code cwdEc;
        std::filesystem::current_path(std::filesystem::u8path(projectRoot), cwdEc);
        if (cwdEc) {
            std::cerr << "[Error] Cannot enter --project-root: " << projectRoot << std::endl;
            return 1;
        }
    }

    std::string configPath = args.configPath.empty()
        ? projectRoot + "/config/agent_settings.local.json"
        : args.configPath;
    bool loaded = CLF::CLFCore::CLFConfigLoader::loadFromFileWithEnv(configPath, config);
    if (!loaded) {
        configPath = projectRoot + "/config/agent_settings.json";
        loaded = CLF::CLFCore::CLFConfigLoader::loadFromFileWithEnv(configPath, config);
    }

    // 2. 日志
    std::string logPath = projectRoot + "/" + config.m_logFile;
    std::error_code ec;
    if (std::filesystem::exists(logPath, ec) && std::filesystem::file_size(logPath, ec) > 0) {
        std::filesystem::rename(logPath, logPath + ".old", ec);
    }
    CLF::CLFCore::CLFLogger::instance().init(
        CLF::CLFCore::CLFLogger::levelFromString(config.m_logLevel),
        logPath,
        config.m_logConsole
    );
    CLF::CLFCore::CLFLogger::instance().info("CLFCode starting, project root: " + projectRoot);

    if (!loaded) {
        CLF::CLFCore::CLFLogger::instance().warn("No config file found, using defaults.");
    }

    if (config.m_apiKey.empty()) {
        CLF::CLFCore::CLFLogger::instance().error(
            "API Key is required. Set CLF_API_KEY or create config/agent_settings.local.json");
        std::cerr << "[Error] API Key is required. Exiting." << std::endl;
        return 1;
    }

    // 3. 非交互模式判定 + prompt 来源
    bool nonInteractive = !args.oneShotPrompt.empty() || !args.promptFilePath.empty();
    std::string prompt;
    if (nonInteractive) {
        if (!args.oneShotPrompt.empty()) {
            prompt = args.oneShotPrompt;
        } else {
            std::ifstream file(args.promptFilePath);
            if (!file.is_open()) {
                std::cerr << "[Error] Cannot open prompt file: " << args.promptFilePath << std::endl;
                return 1;
            }
            std::ostringstream oss;
            oss << file.rdbuf();
            prompt = oss.str();
        }
        // 非交互模式关流式（流式路径内容走 m_output，无 output 会丢失返回值）
        config.m_stream = false;
    }

    // UI 显示策略（设计-UI界面信息显示优化 v1.2 §13.7）：纯函数决策 + 启动日志。
    // V0 仅解析/记录有效值并输出恰好一次诊断；plain/rich 渲染器与 TUI 接线
    // 在 V1 分期落地，此处不改变现有交互渲染路径。`--plain`/`--no-color`
    // 在 V1 实际生效前暂不写入 --help，避免向用户宣称尚不存在的效果。
    CLF::CLFView::CLFUiResolveInput uiInput;
    uiInput.m_config = config.m_ui;
    uiInput.m_cliPlain = args.plain;
    uiInput.m_cliNoColor = args.noColor;
    uiInput.m_nonInteractive = nonInteractive;
    uiInput.m_stdinTty = CLF::CLFCore::CLFPlatform::stdinIsTty();
    uiInput.m_stdoutTty = CLF::CLFCore::CLFPlatform::stdoutIsTty();
    uiInput.m_noColorEnv = CLF::CLFView::hasNonEmptyNoColorEnv(std::getenv("NO_COLOR"));
    const CLF::CLFView::CLFUiResolution uiResolution = CLF::CLFView::resolveUi(uiInput);
    for (const std::string& warning : uiResolution.m_warnings) {
        CLF::CLFCore::CLFLogger::instance().warn(warning);
    }
    CLF::CLFCore::CLFLogger::instance().info(
        std::string("UI display policy resolved: render_mode=")
        + CLF::CLFView::uiRenderModeName(uiResolution.m_renderMode)
        + " color=" + (uiResolution.m_colorEnabled ? "on" : "off")
        + " activity_bar=" + (config.m_ui.m_activityBar ? "on" : "off")
        + " verbose=" + (config.m_ui.m_verbose ? "on" : "off"));

    // 4. 创建 Agent（2.2b：插件管理器先行——file 服务经转发代理注入，
    //    工具经 registerPluginTools 装配；管理器生命周期 > agent（栈序））
    CLF::CLFCore::CLFPluginManager pluginManager;      // 缺省 = exe 目录/plugins
    pluginManager.loadAll();                           // 无插件 → 0，静默降级
    CLF::CLFCore::CLFFileServiceProxy fileProxy(&pluginManager);
    // C-high：计算机使用默认不装配；配置 enabled=true 仅解锁能力，会话仍需 /computer on。
    // 声明在 agent 之前，保证析构时 Manager 晚于 Agent/REPL 释放。
    std::unique_ptr<CLF::CLFCore::CLFComputerUseManager> cuaManager;
    std::unique_ptr<CLF::CLFCore::CLFBackgroundShellManager> backgroundShell;
    CLF::CLFCore::CLFAgentLoop agent(config, nullptr, {}, &fileProxy);   // fileService 第 4 参
    // subagent S2：Manager 声明在 agent 之后（析构早于 agent，子线程不碰悬垂 getter）；
    // 工厂延迟绑定 Manager 自身，真子 agent 在子线程内装配（独立 loop/bus/writer）。
    std::unique_ptr<CLF::CLFCore::CLFSubagentManager> subagentManager;
    subagentManager = std::make_unique<CLF::CLFCore::CLFSubagentManager>(
        config,
        [&](const CLF::CLFCore::CLFSubagentSpec& spec)
            -> std::unique_ptr<CLF::CLFCore::ICLFSubagentChild> {
            return CLF::CLFTools::makeSubagentChild(
                spec, *subagentManager, pluginManager, &fileProxy);
        });
    subagentManager->setParentSessionFileGetter([&agent] { return agent.getActiveSessionFile(); });
    subagentManager->setParentSecurityModeGetter(
        [&agent] { return std::string(agent.getSecurityModeName()); });
    subagentManager->setParentVisionEnabledGetter(
        [&agent] { return agent.isImageInputEnabled(); });
    subagentManager->setAutoWake(config.m_subagentAutoWake);
    CLF::CLFTools::registerBuiltinTools(agent, subagentManager.get());   // 内建 + subagent 工具
    CLF::CLFTools::registerPluginTools(agent, pluginManager);   // 插件工具装配
    if (!nonInteractive) {
        using CLF::CLFCore::CLFBackgroundShellManager;
        backgroundShell = std::make_unique<CLFBackgroundShellManager>(
            CLF::CLFCore::backgroundShellOptionsFromConfig(config));
        backgroundShell->setSessionFileGetter([&agent] { return agent.getActiveSessionFile(); });
        CLF::CLFTools::registerBackgroundShellTools(agent, backgroundShell.get());
        CLF::CLFTools::registerAskUserQuestionTool(agent);
    }
    if (config.m_computerUseEnabled) {
        auto backend = std::make_shared<CLF::CLFCore::CLFComputerUseClientBackend>();
        cuaManager = std::make_unique<CLF::CLFCore::CLFComputerUseManager>(std::move(backend));
        cuaManager->setMasterEnabled(true);
        cuaManager->setModelVisionCapable(agent.isVisionCapableModel());
        cuaManager->setVisionEnabled(agent.isImageInputEnabled());
        cuaManager->setHelperPresent(true);
        agent.setComputerUseManager(cuaManager.get());
        agent.setImageDeliveryObserver(cuaManager.get());
        CLF::CLFTools::registerComputerUseTools(agent, cuaManager.get(), true);
    }

    if (nonInteractive) {
        // QA-only LIVE 自动化：仅显式设置 CLF_CUA_LIVE_AUTOTEST 且配置解锁时，
        // 为 one-shot 测试自动开启会话并确认 CUA 动作。交互模式与未设置环境时绝不启用。
        if (cuaManager && std::getenv("CLF_CUA_LIVE_AUTOTEST") != nullptr) {
            cuaManager->setConfirmHandler([](const CLF::CLFCore::CLFComputerUseConfirmRequest& request) {
                std::cerr << "[CUA-LIVE-QA] auto-approved action=" << request.m_action << std::endl;
                return CLF::CLFCore::CLFCuaConfirmDecision::Allow;
            });
            const auto turnedOn = cuaManager->on();
            if (!turnedOn.m_ok) {
                std::cerr << "[CUA-LIVE-QA] on failed: " << turnedOn.m_errorCode << std::endl;
                return 2;
            }
            for (int i = 0; i < 200; ++i) {
                const auto state = cuaManager->state();
                if (state == CLF::CLFCore::CLFComputerUseState::Ready) break;
                if (state == CLF::CLFCore::CLFComputerUseState::Faulted ||
                    state == CLF::CLFCore::CLFComputerUseState::Disabled) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (cuaManager->state() != CLF::CLFCore::CLFComputerUseState::Ready) {
                const auto snap = cuaManager->snapshot();
                std::cerr << "[CUA-LIVE-QA] not ready: " << snap.m_reasonCode << std::endl;
                return 2;
            }
            std::cerr << "[CUA-LIVE-QA] ready helper=" << cuaManager->helperVersion() << std::endl;
        }
        agent.setSecurityMode(args.allowWrite
            ? CLF::CLFCore::CLFSecurityMode::Auto
            : CLF::CLFCore::CLFSecurityMode::Analyze);
        std::unique_ptr<CLF::CLFTypes::CLFEventBus> headlessBus;
        std::unique_ptr<CLF::CLFCore::CLFSessionWriter> headlessWriter;
        auto flushHeadless = [&]() {
            if (headlessBus) headlessBus->drainAll();
            if (headlessWriter) headlessWriter->pumpOnce();
        };
        if (args.record) {
            agent.setHistoryDir(projectRoot + "/doc/contextHistory");
            headlessBus = std::make_unique<CLF::CLFTypes::CLFEventBus>(false);
            headlessWriter = std::make_unique<CLF::CLFCore::CLFSessionWriter>(
                headlessBus.get(), [&agent] { return agent.getActiveSessionFile(); }, false);
            agent.setEventBus(headlessBus.get());
            agent.beginTurnSession(prompt);
        }
        std::string response = agent.runTurn(prompt);
        if (!response.empty()) std::cout << response << std::endl;
        flushHeadless();
        if (args.record && subagentManager) {
            int rounds = 0;
            while (subagentManager->hasPendingWork()) {
                subagentManager->waitForIdle();
                auto completions = subagentManager->takeCompletions();
                if (completions.empty()) break;
                for (const auto& c : completions) {
                    std::cout << "[subagent] 子任务 " << c.m_info.m_name
                              << (c.m_info.m_status == CLF::CLFCore::CLFSubagentStatus::Completed
                                      ? " 完成" : " 失败")
                              << " (" << c.m_info.m_taskId << " · " << c.m_info.m_tokens << " tok)\n";
                }
                auto notices = CLF::CLFCore::makeSubagentNotices(completions);
                if (notices.empty()) break;
                if (rounds >= 10) {
                    std::cerr << "[subagent] kMaxHeadlessRounds=10 reached; stop draining\n";
                    break;
                }
                CLF::CLFCore::CLFTurnInput synthetic;
                synthetic.m_notices = std::move(notices);
                const auto outcome = agent.runTurnEx(synthetic);
                if (!outcome.m_text.empty()) std::cout << outcome.m_text << std::endl;
                flushHeadless();
                ++rounds;
            }
        }
        if (headlessWriter) {
            agent.setEventBus(nullptr);
            headlessWriter.reset();
            headlessBus.reset();
        }
        return 0;
    }

    // 交互模式
    CLF::CLFTUI::CLFTerminal terminal;
    agent.setOutput(&terminal);

    std::string historyDir = projectRoot + "/doc/contextHistory";
    CLF::CLFCore::CLFSessionManager::migrateLegacyIncomplete(historyDir);
    CLF::CLFCore::CLFSessionManager::cleanupOld(historyDir, 30);

    // UI 设计 v1.2 V1-C：有效 render_mode=rich 且真实 TTY 时启用视图转录层；
    // plain 渲染器尚未接线（保持既有路径），legacy 显式请求走旧路径。
    CLF::CLFTUI::CLFRepl repl(agent, historyDir, &terminal, &pluginManager,
                              backgroundShell.get(), subagentManager.get(),
                              uiResolution.m_renderMode
                                  == CLF::CLFCore::CLFUiRenderMode::Rich,
                              uiResolution.m_colorEnabled,
                              config.m_ui.m_verbose,
                              config.m_ui.m_activityBar);
    return repl.run();
}
