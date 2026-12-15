// CLFCuaInputPlan.cpp — CUA 输入事件纯规划实现

#include "CLFCuaHelper/CLFCuaInputPlan.hpp"

namespace CLF::CLFCua {

namespace {

std::intptr_t makeLParam(int x, int y) {
    return static_cast<std::intptr_t>(
        (static_cast<std::uintptr_t>(static_cast<std::uint16_t>(y)) << 16) |
        static_cast<std::uint16_t>(x));
}

CLFCuaInputPlan failure(CLFInputPlanError error) {
    CLFCuaInputPlan plan;
    plan.m_error = error;
    return plan;
}

} // namespace

CLFCuaInputPlan planClick(CLFMouseButton button, int count, int clientX, int clientY) {
    if (count != 1 && count != 2) return failure(CLFInputPlanError::InvalidCount);
    if (count == 2 && button != CLFMouseButton::Left)
        return failure(CLFInputPlanError::DoubleClickOnlyLeft);
    if (clientX < 0 || clientY < 0 || clientX > 65535 || clientY > 65535)
        return failure(CLFInputPlanError::CoordinateOutOfRange);
    CLFCuaInputPlan plan;
    const auto lp = makeLParam(clientX, clientY);
    CLFWinMessage down = CLFWinMessage::LeftButtonDown;
    CLFWinMessage up = CLFWinMessage::LeftButtonUp;
    std::uintptr_t flag = kMkLeftButton;
    if (button == CLFMouseButton::Right) {
        down = CLFWinMessage::RightButtonDown;
        up = CLFWinMessage::RightButtonUp;
        flag = kMkRightButton;
    } else if (button == CLFMouseButton::Middle) {
        down = CLFWinMessage::MiddleButtonDown;
        up = CLFWinMessage::MiddleButtonUp;
        flag = kMkMiddleButton;
    }
    plan.m_messages.push_back({down, flag, lp});
    plan.m_messages.push_back({up, 0, lp});
    if (count == 2) {
        plan.m_messages.push_back({CLFWinMessage::LeftButtonDoubleClick, flag, lp});
        plan.m_messages.push_back({up, 0, lp});
    }
    return plan;
}

CLFCuaInputPlan planTypeText(std::string_view utf8) {
    if (utf8.empty()) return failure(CLFInputPlanError::TextEmpty);
    std::vector<std::uint16_t> units;
    units.reserve(utf8.size());
    std::size_t i = 0;
    auto continuation = [&](std::size_t at) {
        return at < utf8.size() &&
               (static_cast<unsigned char>(utf8[at]) & 0xC0) == 0x80;
    };
    while (i < utf8.size()) {
        const auto b0 = static_cast<unsigned char>(utf8[i]);
        std::uint32_t cp = 0;
        std::size_t extra = 0;
        if (b0 < 0x80) { cp = b0; extra = 0; }
        else if (b0 >= 0xC2 && b0 <= 0xDF) { cp = b0 & 0x1F; extra = 1; }
        else if (b0 >= 0xE0 && b0 <= 0xEF) { cp = b0 & 0x0F; extra = 2; }
        else if (b0 >= 0xF0 && b0 <= 0xF4) { cp = b0 & 0x07; extra = 3; }
        else return failure(CLFInputPlanError::InvalidUtf8);
        if (i + extra >= utf8.size()) return failure(CLFInputPlanError::InvalidUtf8);
        for (std::size_t k = 1; k <= extra; ++k) {
            if (!continuation(i + k)) return failure(CLFInputPlanError::InvalidUtf8);
            cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3F);
        }
        if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
            (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            return failure(CLFInputPlanError::InvalidUtf8);
        if (cp > 0xFFFF) return failure(CLFInputPlanError::NonBmpUnsupported);
        if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
            return failure(CLFInputPlanError::ControlCharUnsupported);
        units.push_back(static_cast<std::uint16_t>(cp));
        if (units.size() > 2048) return failure(CLFInputPlanError::TextTooLong);
        i += extra + 1;
    }
    CLFCuaInputPlan plan;
    for (auto unit : units)
        plan.m_messages.push_back({CLFWinMessage::Char, unit, 0});
    return plan;
}

} // namespace CLF::CLFCua
