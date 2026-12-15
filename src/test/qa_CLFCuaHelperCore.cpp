// qa_CLFCuaHelperCore.cpp — CUA helper 纯函数边界（HT-04 的纯函数部分；C-low）

#include <boost/ut.hpp>
#include <vector>

#include "CLFCuaHelper/CLFCuaHelperCore.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;

suite qa_CLFCuaHelperCore = [] {
    "HT-04a fitToLongEdge：不放大、等比向下取整、横向/纵向/极小图/非法输入"_test = [] {
        expect(fitToLongEdge({800, 600}, 1920).m_width == 800);
        expect(fitToLongEdge({800, 600}, 1920).m_height == 600);
        const auto landscape = fitToLongEdge({3840, 2160}, 1920);
        expect(landscape.m_width == 1920 && landscape.m_height == 1080);
        const auto portrait = fitToLongEdge({2160, 3840}, 1920);
        expect(portrait.m_width == 1080 && portrait.m_height == 1920);
        const auto odd = fitToLongEdge({3841, 2160}, 1920);
        expect(odd.m_width == 1920);
        expect(odd.m_height == static_cast<int>((2160ll * 1920) / 3841));
        expect(fitToLongEdge({4000, 1}, 1024).m_height == 1);   // 至少 1
        expect(fitToLongEdge({0, 100}, 1920).m_width == 0);
        expect(fitToLongEdge({100, 100}, 0).m_width == 0);
        expect(fitToLongEdge({-5, 100}, 1920).m_width == 0);
    };

    "HT-04b 4MiB PNG 预算：恰 4MiB 允许，4MiB+1 拒绝"_test = [] {
        expect(kCaptureMaxPngBytes == 4ull * 1024 * 1024);
        expect(withinPngBudget(static_cast<std::size_t>(kCaptureMaxPngBytes)));
        expect(!withinPngBudget(static_cast<std::size_t>(kCaptureMaxPngBytes + 1)));
        expect(withinPngBudget(0));
    };

    "HT-04c captureEncodeLadder：≤1920 不缩；>1920 首档1920，后续1536/1280/1024，去重"_test = [] {
        const auto small = captureEncodeLadder({800, 600});
        expect(small.size() == 1u);
        expect(small[0].m_width == 800 && small[0].m_height == 600);

        const auto large = captureEncodeLadder({4000, 3000});
        expect(large.size() == 4u);
        expect(large[0].m_width == 1920 && large[0].m_height == 1440);
        expect(large[1].m_width == 1536 && large[1].m_height == 1152);
        expect(large[2].m_width == 1280 && large[2].m_height == 960);
        expect(large[3].m_width == 1024 && large[3].m_height == 768);

        // 原图长边恰 1920：首档原样，然后继续缩到更低档供 4MiB 重编码。
        const auto atCap = captureEncodeLadder({1920, 1080});
        expect(atCap[0].m_width == 1920 && atCap[0].m_height == 1080);
        expect(atCap.back().m_width == 1024);
        expect(atCap.back().m_height == 576);
        // 小图/非法输入不产生无意义的放大阶梯。
        expect(captureEncodeLadder({300, 200}).size() == 1u);
        expect(captureEncodeLadder({0, 0}).empty());
    };

    "HT-04d 坐标 mapScreenshotPoint：floor 映射、边界内点、越界/零尺寸拒绝"_test = [] {
        const CLFCuaSize shot{1920, 1080};
        const CLFCuaSize client{2401, 1351};
        const auto origin = mapScreenshotPoint(0, 0, shot, client);
        expect(origin.has_value() && origin->m_x == 0 && origin->m_y == 0);
        const auto p = mapScreenshotPoint(1919, 1079, shot, client);
        expect(p.has_value());
        expect(p->m_x == static_cast<int>((1919ll * 2401) / 1920));
        expect(p->m_y == static_cast<int>((1079ll * 1351) / 1080));
        expect(p->m_x < client.m_width && p->m_y < client.m_height);
        const auto mid = mapScreenshotPoint(1, 1, shot, client);
        expect(mid.has_value() && mid->m_x == 1 && mid->m_y == 1);   // floor not round

        expect(!mapScreenshotPoint(-1, 0, shot, client).has_value());
        expect(!mapScreenshotPoint(0, -1, shot, client).has_value());
        expect(!mapScreenshotPoint(1920, 0, shot, client).has_value());
        expect(!mapScreenshotPoint(0, 1080, shot, client).has_value());
        expect(!mapScreenshotPoint(0, 0, {0, 1080}, client).has_value());
        expect(!mapScreenshotPoint(0, 0, shot, {2401, 0}).has_value());
    };
};

int main() {}
