// CLFComputerUsePrompt.hpp — CUA 逐次确认提示的安全渲染（C-high；纯函数可测）

#pragma once

#include "CLFCore/CLFComputerUseManager.hpp"

#include <string>

namespace CLF::CLFCore {

// 仅输出本次动作类别、脱敏窗口标题/应用名/PID 与安全说明；绝不输出 type_text 正文、
// press_key key、窗口 raw HWND/opaque token 或确认请求中不存在的字段。
std::string formatComputerUseConfirmPrompt(const CLFComputerUseConfirmRequest& request,
                                           bool allowSessionGrant = false);

} // namespace CLF::CLFCore
