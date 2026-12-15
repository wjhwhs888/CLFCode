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
};

int main() {}
