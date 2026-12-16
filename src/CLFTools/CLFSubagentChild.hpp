// CLFSubagentChild.hpp — S2 真子 agent 装配（独立 AgentLoop/EventBus/SessionWriter）

#pragma once

#include <atomic>
#include <memory>
#include <string>

#include "CLFCore/CLFSubagentManager.hpp"

namespace CLF::CLFCore { class CLFPluginManager; class CLFSessionWriter; }
namespace CLF::CLFTypes { class CLFEventBus; }
namespace CLF::CLFNetwork { class ICLFHttpClient; }
namespace CLF::CLFPluginApi { class ICLFFileService; }

namespace CLF::CLFTools {

// 子 agent：构造时完成独立 loop/bus/writer/工具/权限/会话装配；run 单回合；
// requestInterrupt 转发 CLI loop sticky；totalTokens 读完成时缓存。
class CLFSubagentChild final : public CLF::CLFCore::ICLFSubagentChild {
public:
    CLFSubagentChild(const CLF::CLFCore::CLFSubagentSpec& spec,
                     CLF::CLFCore::CLFSubagentManager* subagentManager,
                     CLF::CLFCore::CLFPluginManager* pluginManager,
                     CLF::CLFPluginApi::ICLFFileService* fileService,
                     std::shared_ptr<CLF::CLFNetwork::ICLFHttpClient> httpClient = nullptr);
    ~CLFSubagentChild() override;

    CLF::CLFCore::CLFTurnOutcome run() override;
    void requestInterrupt() override;
    long long totalTokens() const override;
    void setProgressObserver(CLF::CLFTypes::ICLFAgentProgressObserver* observer) noexcept override;

    const std::string& childSessionFile() const { return m_sessionFile; }
    CLF::CLFCore::CLFAgentLoop* loopForTest() const;

private:
    CLF::CLFCore::CLFSubagentSpec m_spec;
    std::string m_sessionFile;
    std::atomic<long long> m_tokens{0};
    // 声明顺序 bus → loop → writer（析构 writer→loop→bus；writer 先 drain）
    std::unique_ptr<CLF::CLFTypes::CLFEventBus> m_bus;
    std::unique_ptr<CLF::CLFCore::CLFAgentLoop> m_loop;
    std::unique_ptr<CLF::CLFCore::CLFSessionWriter> m_writer;
};

// main / 测试工厂：manager 用于 subagent 递归工具（allowSubagent 才用）；pluginManager 同父加载。
std::unique_ptr<CLF::CLFCore::ICLFSubagentChild> makeSubagentChild(
    const CLF::CLFCore::CLFSubagentSpec& spec,
    CLF::CLFCore::CLFSubagentManager& subagentManager,
    CLF::CLFCore::CLFPluginManager& pluginManager,
    CLF::CLFPluginApi::ICLFFileService* fileService);

} // namespace CLF::CLFTools
