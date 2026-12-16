// CLFSubagentTool.hpp — subagent 模型可见工具（设计 v3 §3.4/§4.2；S2）

#pragma once

namespace CLF::CLFCore { class CLFAgentLoop; class CLFSubagentManager; }

namespace CLF::CLFTools {

// 向 agent 注册唯一 `subagent` 工具；manager 为空时不注册（fail-closed）。
// describe/prompt 必填；brief 恒定追加子代理输出契约后交 manager.launch。
void registerSubagentTool(CLF::CLFCore::CLFAgentLoop& agent,
                          CLF::CLFCore::CLFSubagentManager* manager);

} // namespace CLF::CLFTools
