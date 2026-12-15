// CLFCuaInputPlan.hpp — CUA helper 输入事件纯规划（设计 v1.1 §6.4；C-low）
// 规划 click（left/right/middle 单次，left 双击）、type_text（BMP）、scroll、press_key。
// 不调用任何 Win32 API；消息数值与 Win32 常量一致，真实投递后续 HT 接 SendMessageTimeoutW。
// 叶窗口定位/真实投递/取消清理不在本切片。

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace CLF::CLFCua {

enum class CLFWinMessage : std::uint32_t {
    LeftButtonDown = 0x0201, LeftButtonUp = 0x0202, LeftButtonDoubleClick = 0x0203,
    RightButtonDown = 0x0204, RightButtonUp = 0x0205,
    MiddleButtonDown = 0x0207, MiddleButtonUp = 0x0208,
    KeyDown = 0x0100, KeyUp = 0x0101,
    Char = 0x0102,
    MouseWheel = 0x020A, MouseHorizontalWheel = 0x020E,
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
    InvalidKey, ScrollNoDelta, ScrollBothAxes, ScrollDeltaOutOfRange,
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

// 单键白名单（无 modifiers）：返回 down→up 两事件；扩展键设置 lParam bit24。
// 只接受名称精确匹配的字母 A-Z、数字0-9、Enter/Escape/Tab/Backspace/Space、
// ArrowLeft/ArrowRight/ArrowUp/ArrowDown、Home/End/PageUp/PageDown/Insert/Delete、F1-F12。
CLFCuaInputPlan planPressKey(std::string_view keyName);

// 真实 EDIT/RichEdit 对纯 WM_KEYDOWN 的 Enter/字母不产生字符；真实投递层在 down/up
// 之间为这些键补一个 WM_CHAR（小写字母反映无 Shift；数字/Space/Enter/Backspace/Tab）。
// 纯 planPressKey 保持 down→up 两事件钉子不变；方向键/功能键/Delete 等无此 fallback。
std::optional<std::uint16_t> pressKeyCharUnit(std::string_view canonicalKeyName);

// scroll 恰好一个非零整数轴。垂直：zDelta=+120*deltaY；水平：zDelta=-120*deltaX。
// wParam 高字为其 16-bit 有符号 zDelta；lParam 为 MAKELPARAM(screenX,screenY)。
// 屏幕坐标允许 -32768..32767；两轴同时非零/零/乘积超 int16 前置拒绝且零消息。
CLFCuaInputPlan planScroll(int deltaX, int deltaY, int screenX, int screenY);

} // namespace CLF::CLFCua
