// CLFBackgroundShellTool.hpp — B2 宿主管辖后台 shell 工具（不经过 tools.command 插件）

#pragma once

namespace CLF::CLFCore { class CLFAgentLoop; class CLFBackgroundShellManager; }

namespace CLF::CLFTools {

// manager 非空才注册恰好一个 run_command_background（risk=Command，独占）。
void registerBackgroundShellTools(CLF::CLFCore::CLFAgentLoop& agent,
                                  CLF::CLFCore::CLFBackgroundShellManager* manager);

} // namespace CLF::CLFTools
