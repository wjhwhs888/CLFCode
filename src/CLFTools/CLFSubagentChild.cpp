// CLFSubagentChild.cpp — S2 真子 agent 装配实现（设计 v3 §4.2 的 11 条）

#include "CLFTools/CLFSubagentChild.hpp"

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFPluginManager.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFSessionWriter.hpp"
#include "CLFTools/CLFBuiltinTools.hpp"
#include "CLFNetwork/ICLFHttpClient.hpp"
#include "CLFPluginApi/CLFFileService.hpp"
#include "CLFTypes/CLFEventBus.hpp"

#include <filesystem>
#include <utility>

namespace CLF::CLFTools {

using CLF::CLFCore::CLFSubagentSpec;

CLFSubagentChild::CLFSubagentChild(
    const CLFSubagentSpec& spec,
    CLF::CLFCore::CLFSubagentManager* subagentManager,
    CLF::CLFCore::CLFPluginManager* pluginManager,
    CLF::CLFPluginApi::ICLFFileService* fileService,
    std::shared_ptr<CLF::CLFNetwork::ICLFHttpClient> httpClient)
    : m_spec(spec) {
    // 1–2：cfg 已由 manager 覆盖 stream=false/contextCompression=false；独立 HTTP/loop。
    m_bus = std::make_unique<CLF::CLFTypes::CLFEventBus>();
    m_loop = std::make_unique<CLF::CLFCore::CLFAgentLoop>(
        spec.m_config, std::move(httpClient), CLF::CLFCore::CLFTimerLabels{}, fileService);

    // 3：builtin + plugin；depth 裁剪：不允许孙代理时不注册 subagent。
    CLF::CLFTools::registerBuiltinTools(*m_loop, spec.m_allowSubagent ? subagentManager : nullptr);
    if (pluginManager) CLF::CLFTools::registerPluginTools(*m_loop, *pluginManager);

    // 4：继承父级当前安全模式（构造只读 config 初值，运行时切换须显式覆盖）。
    m_loop->setSecurityMode(CLF::CLFCore::CLFSecurityPolicy::modeFromString(spec.m_securityMode));
    // 5：无交互 UI，确认一律拒绝且记日志（空回调 fail-open，必须显式 deny）。
    m_loop->setConfirmCallback([](const std::string& prompt) {
        CLF::CLFCore::CLFLogger::instance().info("[Subagent] confirm denied: " + prompt);
        return false;
    });
    // 6：不调用 setOutput；子 loop 不绑任何 terminal 输出。

    // 7：独立总线/写手；父总线零新增生产者。
    m_loop->setEventBus(m_bus.get());
    m_writer = std::make_unique<CLF::CLFCore::CLFSessionWriter>(
        m_bus.get(), [this] { return m_loop->getActiveSessionFile(); });

    // 8：独立子目录：<historyDir>/subagents/<父stem>/<taskId>/（manager 已拼父 stem）。
    const std::string taskId = spec.m_taskId.empty() ? std::string("sub-unknown") : spec.m_taskId;
    std::filesystem::path root;
    if (spec.m_historyDir.empty()) {
        root = std::filesystem::current_path() / "subagents" / "_unsaved";
    } else {
        root = std::filesystem::u8path(spec.m_historyDir);
    }
    root /= std::filesystem::u8path(taskId);
    std::string childHistoryDir = root.u8string();
    m_loop->setHistoryDir(childHistoryDir);
    // 11：继承父级运行时 /vision（多模态交叉）。
    if (spec.m_visionEnabled) m_loop->setImageInputEnabled(true);
    // 不设 todo、不 resume、不 closeSessionFileWithSummary（退出不生成摘要）。
    m_sessionFile = m_loop->beginTurnSession("subagent-" + spec.m_name);
}

CLFSubagentChild::~CLFSubagentChild() = default;

CLF::CLFCore::CLFTurnOutcome CLFSubagentChild::run() {
    CLF::CLFCore::CLFTurnInput input;
    input.m_text = m_spec.m_brief;
    CLF::CLFCore::CLFTurnOutcome outcome = m_loop->runTurnEx(input);
    // 9/10：结果取 m_text（最后一条 assistant 全文）；tokens 完成后缓存。
    m_tokens.store(m_loop->getTotalTokensUsed(), std::memory_order_release);
    return outcome;
}

void CLFSubagentChild::requestInterrupt() {
    if (m_loop) m_loop->requestInterrupt();
}

long long CLFSubagentChild::totalTokens() const {
    return m_tokens.load(std::memory_order_acquire);
}

void CLFSubagentChild::setProgressObserver(
    CLF::CLFTypes::ICLFAgentProgressObserver* observer) noexcept {
    try {
        if (m_loop) m_loop->setProgressObserver(observer);
    } catch (...) {
        // 只读观测不得影响子代理构造/运行/取消。
    }
}

CLF::CLFCore::CLFAgentLoop* CLFSubagentChild::loopForTest() const {
    return m_loop.get();
}

std::unique_ptr<CLF::CLFCore::ICLFSubagentChild> makeSubagentChild(
    const CLFSubagentSpec& spec,
    CLF::CLFCore::CLFSubagentManager& subagentManager,
    CLF::CLFCore::CLFPluginManager& pluginManager,
    CLF::CLFPluginApi::ICLFFileService* fileService) {
    return std::make_unique<CLFSubagentChild>(
        spec, &subagentManager, &pluginManager, fileService);
}

} // namespace CLF::CLFTools
