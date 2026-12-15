// CLFCuaHelperCore.cpp — CUA helper 纯逻辑实现（不依赖 Win32）

#include "CLFCuaHelper/CLFCuaHelperCore.hpp"

#include <algorithm>

namespace CLF::CLFCua {

CLFCuaSize fitToLongEdge(CLFCuaSize source, int longEdge) {
    if (source.m_width <= 0 || source.m_height <= 0 || longEdge <= 0) return {};
    const int sourceLong = (std::max)(source.m_width, source.m_height);
    if (sourceLong <= longEdge) return source;
    if (source.m_width >= source.m_height) {
        const int height = static_cast<int>(
            (static_cast<long long>(source.m_height) * longEdge) / source.m_width);
        return {longEdge, (std::max)(1, height)};
    }
    const int width = static_cast<int>(
        (static_cast<long long>(source.m_width) * longEdge) / source.m_height);
    return {(std::max)(1, width), longEdge};
}

std::vector<CLFCuaSize> captureEncodeLadder(CLFCuaSize source) {
    std::vector<CLFCuaSize> ladder;
    if (source.m_width <= 0 || source.m_height <= 0) return ladder;
    const CLFCuaSize first = fitToLongEdge(source, kCaptureMaxLongEdge);
    if (first.m_width <= 0 || first.m_height <= 0) return ladder;
    ladder.push_back(first);
    for (int cap : {1536, 1280, kCaptureMinLongEdge}) {
        const CLFCuaSize candidate = fitToLongEdge(source, cap);
        if (candidate.m_width <= 0 || candidate.m_height <= 0) continue;
        const auto& last = ladder.back();
        if (candidate.m_width == last.m_width && candidate.m_height == last.m_height) continue;
        ladder.push_back(candidate);
    }
    return ladder;
}

std::optional<CLFCuaPoint> mapScreenshotPoint(int x, int y, CLFCuaSize shot,
                                              CLFCuaSize client) {
    if (shot.m_width <= 0 || shot.m_height <= 0 ||
        client.m_width <= 0 || client.m_height <= 0) return std::nullopt;
    if (x < 0 || y < 0 || x >= shot.m_width || y >= shot.m_height) return std::nullopt;
    const int mappedX = static_cast<int>(
        (static_cast<long long>(x) * client.m_width) / shot.m_width);
    const int mappedY = static_cast<int>(
        (static_cast<long long>(y) * client.m_height) / shot.m_height);
    if (mappedX < 0 || mappedY < 0 ||
        mappedX >= client.m_width || mappedY >= client.m_height) return std::nullopt;
    return CLFCuaPoint{mappedX, mappedY};
}

} // namespace CLF::CLFCua
