// CLFCuaTypes.hpp — CUA 独立底层共享 DTO/常量（CUA 设计 v1.1 §2.1/§6.4/§6.5）
// C-low 仅新目录/新 target；本头不依赖 core/tui/network/plugin_api。

#pragma once

#include <cstddef>
#include <cstdint>

namespace CLF::CLFCua {

inline constexpr std::uint32_t kProtocolVersion = 1;
inline constexpr std::size_t kMaxRequestBytes = 64 * 1024;
inline constexpr std::size_t kMaxResponseBytes = 256 * 1024;

// §6.4 输入动作预算（纯函数；helper 与父进程共用，不各自硬编码）
inline constexpr int kEventTimeoutMs = 250;
inline constexpr int kCleanupReserveMs = 1500;
inline constexpr int kParentTransportMs = 500;
inline constexpr int kHelloTimeoutMs = 3000;
inline constexpr int kScreenshotTimeoutMs = 5000;
inline constexpr int kCancelGraceMs = kCleanupReserveMs + kParentTransportMs;

inline constexpr int helperBudgetMs(int plannedEvents) {
    return plannedEvents * kEventTimeoutMs + kCleanupReserveMs;
}
inline constexpr int parentWaitMs(int plannedEvents) {
    return helperBudgetMs(plannedEvents) + kParentTransportMs;
}
inline constexpr int cancelGraceMs() { return kCancelGraceMs; }

// 单动作计划事件数（与设计 §6.4 一致；括号仅单键，无 modifiers 组合键）
inline constexpr int clickPlannedEvents(bool left, int count) {
    if (left && count == 2) return 4;   // down/up/dblclk/up
    return 2;                            // left/right/middle 单击
}
inline constexpr int scrollPlannedEvents() { return 1; }
inline constexpr int pressKeyPlannedEvents() { return 2; }
inline constexpr int typeTextPlannedEvents(std::size_t bmpChars) {
    return bmpChars > 2048 ? 2048 : static_cast<int>(bmpChars);
}

enum class CLFCuaMethod : std::uint8_t {
    Hello, ListWindows, Screenshot, Click, Scroll, TypeText, PressKey, Shutdown, Cancel
};

} // namespace CLF::CLFCua
