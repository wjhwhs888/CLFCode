// CLFCommandDispatcher.hpp — REPL 命令注册表分发器
// 命令注册表模式：新增命令只需注册，不修改已有代码（OCP）
//
// example:
//   CLFCommandDispatcher dispatcher(agent, historyDir, output, onExit);
//   dispatcher.handle("/model");  // 显示模型信息

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "CLFTypes/CLFActivity.hpp"

namespace CLF::CLFCore { class CLFAgentLoop; class CLFPluginManager; class CLFBackgroundShellManager; class CLFSubagentManager; }
namespace CLF::CLFTypes { class ICLFOutput; }

namespace CLF::CLFTUI {

// ---- 命令 handler 签名 ----
// 参数: 命令名 (/xxx)、参数字符串（不含命令名，已 trim）、Agent、历史目录、输出
// 返回: true = 已处理
using CLFCommandHandler = std::function<bool(
    const std::string& cmdName,
    const std::string& args,
    CLF::CLFCore::CLFAgentLoop& agent,
    const std::string& historyDir,
    CLF::CLFTypes::ICLFOutput* output)>;

// ---- 命令注册项 ----
struct CLFCommand {
    std::string       m_name;         // "/exit"（含前缀）
    std::string       m_description;  // 帮助文本
    CLFCommandHandler m_handler;
};

class CLFCommandDispatcher {
public:
    CLFCommandDispatcher(CLF::CLFCore::CLFAgentLoop& agent,
                         const std::string& historyDir,
                         CLF::CLFTypes::ICLFOutput* output,
                         std::function<void()> onExit,
                         // 2.2c：/plugin 命令注入（可空 = 无插件管理）
                         CLF::CLFCore::CLFPluginManager* pluginManager = nullptr);

    // 注册命令（内部调用，构造时批量注册内置命令）
    void registerCommand(CLFCommand cmd);

    // 处理 /xxx 输入，返回 true 表示已处理（非命令返回 false）
    bool handle(const std::string& input);

    // 获取当前模式名（代理 agent，单一权威源）
    std::string modeName() const;

    // 设置退出回调（screen 创建后注入）
    void setOnExit(std::function<void()> cb) { m_onExit = std::move(cb); }

    // 2.2c：busy 判定回调（run() 里 asyncSubmit 创建后延迟注入——同 onExit 模式；
    // 未注入 = 不判定对话中状态）
    void setBusyChecker(std::function<bool()> cb) { m_isBusy = std::move(cb); }

    // 获取注册表（供 /help 等遍历）
    const std::vector<CLFCommand>& commands() const { return m_commands; }

    // 前缀匹配查询（输入候选面板与 /help 展示用；注册表查询职责归 Dispatcher）
    // 纯前缀语义：不含空格判定——空格收起属 UI 交互语义，在 ReplView 层判定。
    // 注册表是命令清单唯一权威源：分发、/help、候选面板三处消费同一份数据。
    // example:
    //   auto m = dispatcher.matchingCommands("/c");  // → /clear, /config, /context
    std::vector<const CLFCommand*> matchingCommands(const std::string& prefix) const;

    // 2.2c：插件管理器与忙碌判定（/plugin 命令 handler 经此访问）
    CLF::CLFCore::CLFPluginManager* pluginManager() const { return m_pluginManager; }
    bool busy() const { return m_isBusy ? m_isBusy() : false; }

    // B：后台 shell manager（非拥有，可空）；/background 与 /clear/resume/exit 生命周期用
    void setBackgroundShellManager(CLF::CLFCore::CLFBackgroundShellManager* manager) {
        m_backgroundShell = manager;
    }
    CLF::CLFCore::CLFBackgroundShellManager* backgroundShellManager() const {
        return m_backgroundShell;
    }
    void setSubagentManager(CLF::CLFCore::CLFSubagentManager* manager) { m_subagents = manager; }
    CLF::CLFCore::CLFSubagentManager* subagentManager() const { return m_subagents; }

    // V2a：/tasks 只读活动快照来源（Repl 注入 Hub.currentItems 拷贝；未注入=空）。
    using CLFActivityItemsProvider = std::function<std::vector<CLF::CLFTypes::CLFActivityItem>()>;
    void setActivityProvider(CLFActivityItemsProvider provider) {
        m_activityProvider = std::move(provider);
    }
    std::vector<CLF::CLFTypes::CLFActivityItem> activityItems() const {
        return m_activityProvider ? m_activityProvider() : std::vector<CLF::CLFTypes::CLFActivityItem>{};
    }

private:
    CLF::CLFCore::CLFAgentLoop& m_agent;
    std::string m_historyDir;
    CLF::CLFTypes::ICLFOutput* m_output;
    std::function<void()> m_onExit;
    CLF::CLFCore::CLFPluginManager* m_pluginManager;   // 非拥有（可空）
    std::function<bool()> m_isBusy;
    CLF::CLFCore::CLFBackgroundShellManager* m_backgroundShell = nullptr;
    CLF::CLFCore::CLFSubagentManager* m_subagents = nullptr;
    CLFActivityItemsProvider m_activityProvider;

    std::vector<CLFCommand> m_commands;  // 注册表（线性搜索，11 个命令性能充足）
};

// 注册所有内置斜杠命令（由 CLFCommandDispatcher 构造时调用）
void registerBuiltinCommands(CLFCommandDispatcher& dispatcher);

} // namespace CLF::CLFTUI
