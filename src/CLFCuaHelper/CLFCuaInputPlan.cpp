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

CLFCuaInputPlan planPressKey(std::string_view keyName) {
    unsigned int vk = 0;
    bool extended = false;
    auto isBetween = [&](char lo, char hi) {
        return keyName.size() == 1 && keyName[0] >= lo && keyName[0] <= hi;
    };
    if (isBetween('A', 'Z')) vk = static_cast<unsigned int>(keyName[0]);
    else if (isBetween('0', '9')) vk = static_cast<unsigned int>(keyName[0]);
    else if (keyName == "Enter") vk = 0x0D;
    else if (keyName == "Escape") vk = 0x1B;
    else if (keyName == "Tab") vk = 0x09;
    else if (keyName == "Backspace") vk = 0x08;
    else if (keyName == "Space") vk = 0x20;
    else if (keyName == "ArrowLeft") { vk = 0x25; extended = true; }
    else if (keyName == "ArrowUp") { vk = 0x26; extended = true; }
    else if (keyName == "ArrowRight") { vk = 0x27; extended = true; }
    else if (keyName == "ArrowDown") { vk = 0x28; extended = true; }
    else if (keyName == "Home") { vk = 0x24; extended = true; }
    else if (keyName == "End") { vk = 0x23; extended = true; }
    else if (keyName == "PageUp") { vk = 0x21; extended = true; }
    else if (keyName == "PageDown") { vk = 0x22; extended = true; }
    else if (keyName == "Insert") { vk = 0x2D; extended = true; }
    else if (keyName == "Delete") { vk = 0x2E; extended = true; }
    else if (keyName.size() >= 2 && keyName.size() <= 3 && keyName[0] == 'F') {
        int n = 0;
        for (std::size_t i = 1; i < keyName.size(); ++i) {
            if (keyName[i] < '0' || keyName[i] > '9') { n = 0; break; }
            n = n * 10 + (keyName[i] - '0');
        }
        if (n >= 1 && n <= 12) vk = static_cast<unsigned int>(0x70 + n - 1);
    }
    if (vk == 0) return failure(CLFInputPlanError::InvalidKey);
    const std::intptr_t ext = extended ? (static_cast<std::intptr_t>(1) << 24) : 0;
    // KEYUP 设置 previous-state(bit30) 与 transition(bit31)；repeat count=1。
    const std::intptr_t downLp = 1 | ext;
    const std::intptr_t upLp = 1 | ext | (static_cast<std::intptr_t>(1) << 30) |
                               (static_cast<std::intptr_t>(1) << 31);
    CLFCuaInputPlan plan;
    plan.m_messages.push_back({CLFWinMessage::KeyDown, static_cast<std::uintptr_t>(vk), downLp});
    plan.m_messages.push_back({CLFWinMessage::KeyUp, static_cast<std::uintptr_t>(vk), upLp});
    return plan;
}

CLFCuaInputPlan planScroll(int deltaX, int deltaY, int screenX, int screenY) {
    if (deltaX == 0 && deltaY == 0) return failure(CLFInputPlanError::ScrollNoDelta);
    if (deltaX != 0 && deltaY != 0) return failure(CLFInputPlanError::ScrollBothAxes);
    if (screenX < -32768 || screenX > 32767 || screenY < -32768 || screenY > 32767)
        return failure(CLFInputPlanError::CoordinateOutOfRange);
    const long long z = deltaY != 0 ? 120LL * deltaY : -120LL * deltaX;
    if (z < -32768 || z > 32767) return failure(CLFInputPlanError::ScrollDeltaOutOfRange);
    const std::uintptr_t packedDelta =
        static_cast<std::uintptr_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(z)));
    CLFCuaInputPlan plan;
    plan.m_messages.push_back({deltaY != 0 ? CLFWinMessage::MouseWheel : CLFWinMessage::MouseHorizontalWheel,
                               packedDelta << 16,
                               makeLParam(screenX, screenY)});
    return plan;
}

std::optional<std::uint16_t> pressKeyCharUnit(std::string_view keyName) {
    if (keyName.size() == 1) {
        const char c = keyName[0];
        if (c >= 'A' && c <= 'Z')
            return static_cast<std::uint16_t>(c - 'A' + 'a');
        if (c >= '0' && c <= '9')
            return static_cast<std::uint16_t>(c);
        return std::nullopt;
    }
    if (keyName == "Space") return static_cast<std::uint16_t>(' ');
    if (keyName == "Enter") return static_cast<std::uint16_t>('\r');
    if (keyName == "Backspace") return static_cast<std::uint16_t>('\b');
    if (keyName == "Tab") return static_cast<std::uint16_t>('\t');
    return std::nullopt;
}

} // namespace CLF::CLFCua
