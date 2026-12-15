// CLFCuaInputPlan.hpp — CUA helper 输入事件纯规划（设计 v1.1 §6.4；C-low）
// 本切片只规划 click（left/right/middle 单次，left 双击）与 type_text（BMP）。
// 不调用任何 Win32 API；消息数值与 Win32 常量一致，真实投递后续 HT 接 SendMessageTimeoutW。
// press_key/scroll 与叶窗口定位不在本切片。

#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace CLF::CLFCua {

enum class CLFWinMessage : std::uint32_t {
    LeftButtonDown = 0x0201, LeftButtonUp = 0x0202, LeftButtonDoubleClick = 0x0203,
    RightButtonDown = 0x0204, RightButtonUp = 0x0205,
    MiddleButtonDown = 0x0207, MiddleButtonUp = 0x0208,
    Char = 0x0102,
};

inline constexpr std::uintptr_t kMkLeftButton = 0x0001;
inline constexpr std::uintptr_t kMkRightButton = 0x0002;
inline constexpr std::uintptr_t kMkMiddleButton = 0x0010;

enum class CLFMouseButton { Left, Right, Middle };

struct CLFCuaInputMessage {
    CLFWinMessage m_message = CLFWinMessage::Char;
    std::uintptr_t m_wParam = 0;
    std::intptr_t m_lParam = 0;          // client messages: MAKELPARAM(x,y)
};

enum class CLFInputPlanError {
    None, InvalidButton, InvalidCount, DoubleClickOnlyLeft,
    CoordinateOutOfRange, TextEmpty, TextTooLong,
    InvalidUtf8, NonBmpUnsupported, ControlCharUnsupported,
};

struct CLFCuaInputPlan {
    CLFInputPlanError m_error = CLFInputPlanError::None;
    std::vector<CLFCuaInputMessage> m_messages;
    bool ok() const { return m_error == CLFInputPlanError::None; }
};

// count=1：down/up；count=2 仅 left：down/up/dblclk/up（wParam 按 MK_*；up=0）。
CLFCuaInputPlan planClick(CLFMouseButton button, int count, int clientX, int clientY);

// UTF-8→UTF-16：仅 BMP 可打印、无控制/孤立代理；每个 UTF-16 code unit 一个 WM_CHAR。
// 非 BMP(emoji)/非法 UTF-8/控制字符/超过 2048 单元 前置拒绝且零消息。
CLFCuaInputPlan planTypeText(std::string_view utf8);

} // namespace CLF::CLFCua
