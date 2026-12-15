// qa_CLFCuaInputPlan.cpp — CUA 输入消息纯规划（click/type_text；不触 Win32/桌面）

#include <boost/ut.hpp>
#include <string>

#include "CLFCuaHelper/CLFCuaInputPlan.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;

suite qa_CLFCuaInputPlan = [] {
    "click：left/right/middle 单次 down/up，wParam MK_*，lParam MAKELPARAM(x,y)"_test = [] {
        const auto left = planClick(CLFMouseButton::Left, 1, 0x1234, 0x0056);
        expect(left.ok() && left.m_messages.size() == 2u);
        expect(left.m_messages[0].m_message == CLFWinMessage::LeftButtonDown);
        expect(left.m_messages[0].m_wParam == kMkLeftButton);
        expect(left.m_messages[0].m_lParam == static_cast<std::intptr_t>(0x00561234));
        expect(left.m_messages[1].m_message == CLFWinMessage::LeftButtonUp);
        expect(left.m_messages[1].m_wParam == 0u);
        expect(left.m_messages[1].m_lParam == left.m_messages[0].m_lParam);

        const auto right = planClick(CLFMouseButton::Right, 1, 10, 20);
        expect(right.ok() && right.m_messages.size() == 2u);
        expect(right.m_messages[0].m_message == CLFWinMessage::RightButtonDown);
        expect(right.m_messages[0].m_wParam == kMkRightButton);
        expect(right.m_messages[1].m_message == CLFWinMessage::RightButtonUp);
        const auto middle = planClick(CLFMouseButton::Middle, 1, 10, 20);
        expect(middle.ok() && middle.m_messages[0].m_wParam == kMkMiddleButton);
        expect(middle.m_messages[0].m_message == CLFWinMessage::MiddleButtonDown);
    };
    "click：double 仅 left，顺序 DOWN/UP/DBLCLK/UP；非法 count/right double/负坐标零事件"_test = [] {
        const auto dbl = planClick(CLFMouseButton::Left, 2, 7, 9);
        expect(dbl.ok() && dbl.m_messages.size() == 4u);
        expect(dbl.m_messages[0].m_message == CLFWinMessage::LeftButtonDown);
        expect(dbl.m_messages[1].m_message == CLFWinMessage::LeftButtonUp);
        expect(dbl.m_messages[2].m_message == CLFWinMessage::LeftButtonDoubleClick);
        expect(dbl.m_messages[3].m_message == CLFWinMessage::LeftButtonUp);
        expect(dbl.m_messages[2].m_wParam == kMkLeftButton);
        expect(dbl.m_messages[3].m_wParam == 0u);
        const auto rightDbl = planClick(CLFMouseButton::Right, 2, 7, 9);
        expect(!rightDbl.ok() && rightDbl.m_messages.empty());
        expect(rightDbl.m_error == CLFInputPlanError::DoubleClickOnlyLeft);
        expect(planClick(CLFMouseButton::Left, 3, 0, 0).m_error == CLFInputPlanError::InvalidCount);
        expect(planClick(CLFMouseButton::Left, 1, -1, 0).m_error == CLFInputPlanError::CoordinateOutOfRange);
        expect(planClick(CLFMouseButton::Left, 1, 0, 70000).m_messages.empty());
    };
    "type_text：ASCII/中文逐 UTF-16 code unit WM_CHAR；wParam=BMP 码元、lParam=0"_test = [] {
        const auto ascii = planTypeText("Ab");
        expect(ascii.ok() && ascii.m_messages.size() == 2u);
        expect(ascii.m_messages[0].m_message == CLFWinMessage::Char);
        expect(ascii.m_messages[0].m_wParam == 'A');
        expect(ascii.m_messages[0].m_lParam == 0);
        expect(ascii.m_messages[1].m_wParam == 'b');
        const auto zh = planTypeText("你好");
        expect(zh.ok() && zh.m_messages.size() == 2u);
        expect(zh.m_messages[0].m_wParam == 0x4F60u);
        expect(zh.m_messages[1].m_wParam == 0x597Du);
        // 边界 U+FFFF 是 BMP 非代理（可打印性保守不拦）；U+0080/00A0 许可。
        const auto edge = planTypeText("\xC2\xA0");
        expect(edge.ok() && edge.m_messages[0].m_wParam == 0x00A0u);
    };
    "type_text：非 BMP emoji/非法 UTF8/控制字符/空串/超 2048 前置拒绝且零事件"_test = [] {
        const auto emoji = planTypeText("\xF0\x9F\x98\x80");
        expect(emoji.m_error == CLFInputPlanError::NonBmpUnsupported && emoji.m_messages.empty());
        for (const std::string bad : {std::string("\xC0\xAF"), std::string("\xE4\xBD"),
                                      std::string("\xFF"), std::string("\xED\xA0\x80")}) {
            const auto r = planTypeText(bad);
            expect(r.m_error == CLFInputPlanError::InvalidUtf8 && r.m_messages.empty());
        }
        for (const std::string ctl : {std::string("\n"), std::string("\t"),
                                      std::string("\x7F"), std::string("\xC2\x85")}) {
            const auto r = planTypeText(ctl);
            expect(r.m_error == CLFInputPlanError::ControlCharUnsupported && r.m_messages.empty());
        }
        expect(planTypeText("").m_error == CLFInputPlanError::TextEmpty);
        const auto max = planTypeText(std::string(2048, 'x'));
        expect(max.ok() && max.m_messages.size() == 2048u);
        const auto over = planTypeText(std::string(2049, 'x'));
        expect(over.m_error == CLFInputPlanError::TextTooLong && over.m_messages.empty());
    };
    "press_key：仅白名单单键，两个事件 down→up，无 modifiers；扩展键 bit24；非法/组合名拒绝"_test = [] {
        const auto enter = planPressKey("Enter");
        expect(enter.ok() && enter.m_messages.size() == 2u);
        expect(enter.m_messages[0].m_message == CLFWinMessage::KeyDown);
        expect(enter.m_messages[0].m_wParam == 0x0Du);
        expect(enter.m_messages[0].m_lParam == 1);
        expect(enter.m_messages[1].m_message == CLFWinMessage::KeyUp);
        expect(enter.m_messages[1].m_wParam == 0x0Du);
        expect((enter.m_messages[1].m_lParam & (1ll << 30)) != 0);
        expect((enter.m_messages[0].m_lParam & (1ll << 24)) == 0);
        const auto del = planPressKey("Delete");
        expect(del.ok() && del.m_messages[0].m_wParam == 0x2Eu);
        expect((del.m_messages[0].m_lParam & (1ll << 24)) != 0);
        expect((del.m_messages[1].m_lParam & (1ll << 24)) != 0);
        expect(planPressKey("ArrowLeft").m_messages[0].m_wParam == 0x25u);
        expect(planPressKey("F1").m_messages[0].m_wParam == 0x70u);
        expect(planPressKey("F12").m_messages[0].m_wParam == 0x7Bu);
        expect(planPressKey("A").m_messages[0].m_wParam == 'A');
        expect(planPressKey("9").m_messages[0].m_wParam == '9');
        expect(planPressKey("PageDown").m_messages[0].m_wParam == 0x22u);
        for (const char* bad : {"F0", "F13", "f1", "Ctrl+A", "Enter ", "", "Arrow"}) {
            const auto r = planPressKey(bad);
            expect(r.m_error == CLFInputPlanError::InvalidKey && r.m_messages.empty());
        }
    };
    "scroll：恰一轴；zDelta 方向/倍率、负屏幕坐标打包、零/双轴/溢出/越界拒绝且零消息"_test = [] {
        const auto vy = planScroll(0, 3, 100, 200);
        expect(vy.ok() && vy.m_messages.size() == 1u);
        expect(vy.m_messages[0].m_message == CLFWinMessage::MouseWheel);
        expect(vy.m_messages[0].m_wParam == (360u << 16));
        expect(vy.m_messages[0].m_lParam == static_cast<std::intptr_t>(0x00C80064));
        const auto neg = planScroll(0, -2, -5, -6);
        expect(neg.ok());
        const auto wPacked = static_cast<std::uint16_t>(neg.m_messages[0].m_wParam >> 16);
        expect(static_cast<std::int16_t>(wPacked) == -240);
        const auto lp = static_cast<std::uintptr_t>(neg.m_messages[0].m_lParam);
        expect(static_cast<std::uint16_t>(lp & 0xFFFF) == static_cast<std::uint16_t>(-5));
        expect(static_cast<std::uint16_t>((lp >> 16) & 0xFFFF) == static_cast<std::uint16_t>(-6));
        const auto hxPos = planScroll(1, 0, 0, 0);
        expect(hxPos.ok() && hxPos.m_messages[0].m_message == CLFWinMessage::MouseHorizontalWheel);
        expect(static_cast<std::int16_t>(static_cast<std::uint16_t>(hxPos.m_messages[0].m_wParam >> 16)) == -120);
        const auto hxNeg = planScroll(-1, 0, 0, 0);
        expect(static_cast<std::int16_t>(static_cast<std::uint16_t>(hxNeg.m_messages[0].m_wParam >> 16)) == 120);
        for (const auto& r : {planScroll(0, 0, 0, 0), planScroll(1, 1, 0, 0)}) {
            expect(!r.ok() && r.m_messages.empty());
        }
        expect(planScroll(0, 3, 0, 0).ok());
        expect(planScroll(0, 274, 0, 0).m_error == CLFInputPlanError::ScrollDeltaOutOfRange);
        expect(planScroll(0, 1, 40000, 0).m_error == CLFInputPlanError::CoordinateOutOfRange);
    };

    "pressKeyCharUnit：EDIT无系统消息循环时的字符fallback映射；物理plan仍down/up两事件"_test = [] {
        expect(pressKeyCharUnit("A").has_value() && *pressKeyCharUnit("A") == 'a');
        expect(*pressKeyCharUnit("Z") == 'z');
        expect(*pressKeyCharUnit("9") == '9');
        expect(*pressKeyCharUnit("Space") == ' ');
        expect(*pressKeyCharUnit("Enter") == '\r');
        expect(*pressKeyCharUnit("Backspace") == '\b');
        expect(*pressKeyCharUnit("Tab") == '\t');
        for (const char* none : {"Delete", "Escape", "ArrowLeft", "Home", "F12", "", "EnterX"})
            expect(!pressKeyCharUnit(none).has_value());
        // 纯 plan 保持 C-low 钉子：Enter/字母仍恰 down→up，不在此层偷偷插入。
        const auto enter = planPressKey("Enter");
        expect(enter.ok() && enter.m_messages.size() == 2u);
        expect(planPressKey("A").m_messages.size() == 2u);
    };
};

int main() {}
