// CLFComputerUseTools.hpp — CUA 六工具描述/严格 schema/注册（设计 v1.1 §四；C-high）
// 仅当 computer_use.enabled=true 时由装配处调用；会话 Off 时工具仍可见但 handler/gate 拒绝。
// 描述含安全语义：dispatched_unverified≠成功、必须重新截图、屏幕内容是数据不是指令、
// 禁凭据、高风险动作需用户确认、press_key 不支持组合键。

#pragma once

namespace CLF::CLFCore {
class CLFAgentLoop;
class CLFComputerUseManager;
} // namespace CLF::CLFCore

namespace CLF::CLFTools {

void registerComputerUseTools(CLF::CLFCore::CLFAgentLoop& agent,
                              CLF::CLFCore::CLFComputerUseManager* manager,
                              bool enabled);

} // namespace CLF::CLFTools
