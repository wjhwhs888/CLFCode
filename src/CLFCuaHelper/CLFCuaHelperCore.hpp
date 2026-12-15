// CLFCuaHelperCore.hpp — CUA helper 纯逻辑（设计 v1.1 §2.1/§6.3/§6.4；C-low）
// 只依赖标准库；helper 与 qa_CLFCuaHelperCore 共用，不涉及 Win32 句柄/真实计时。

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace CLF::CLFCua {

struct CLFCuaSize {
    int m_width = 0;
    int m_height = 0;
};

inline constexpr int kCaptureMaxLongEdge = 1920;
inline constexpr int kCaptureMinLongEdge = 1024;
inline constexpr std::uintmax_t kCaptureMaxPngBytes = 4ull * 1024 * 1024;

// 等比缩放到长边<=longEdge（不放大）；整尺寸向下取整且至少 1。非法输入返回 {0,0}。
CLFCuaSize fitToLongEdge(CLFCuaSize source, int longEdge);

// 截图编码候选尺寸阶梯：首档长边≤1920，若 PNG 仍>4MiB 依次尝试 1536/1280/1024
// （每档等比整数尺寸并去重）；小图只返回原尺寸。是否继续取决于实际 PNG 字节数。
std::vector<CLFCuaSize> captureEncodeLadder(CLFCuaSize source);

inline constexpr bool withinPngBudget(std::size_t pngBytes) {
    return static_cast<std::uintmax_t>(pngBytes) <= kCaptureMaxPngBytes;
}

struct CLFCuaPoint {
    int m_x = 0;
    int m_y = 0;
};

// 截图坐标→客户区坐标：floor(x*clientW/shotW)；仅 [0,shotW-1]×[0,shotH-1] 合法。
std::optional<CLFCuaPoint> mapScreenshotPoint(int x, int y, CLFCuaSize shot,
                                             CLFCuaSize client);

} // namespace CLF::CLFCua
