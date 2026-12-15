// qa_CLFCuaWin32Capture.cpp — 真实自建 Win32 窗口 PrintWindow 客户区 → PNG 探针

#include <boost/ut.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "CLFCuaHelper/CLFCuaWin32Capture.hpp"
#include "CLFCuaHelper/CLFCuaHelperCore.hpp"
#include <dwmapi.h>
#include <gdiplus.h>

using namespace boost::ut;
using namespace CLF::CLFCua;

namespace {
constexpr COLORREF kProbeColor = RGB(12, 34, 56);
COLORREF g_paintColor = kProbeColor;
std::vector<std::uint32_t> g_noisePixels;
int g_noiseWidth = 0;
int g_noiseHeight = 0;

LRESULT CALLBACK paintWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        HBRUSH brush = CreateSolidBrush(g_paintColor);
        FillRect(dc, &rc, brush);
        DeleteObject(brush);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_DESTROY) return 0;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK noiseWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = g_noiseWidth;
        bmi.bmiHeader.biHeight = -g_noiseHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        if (g_noiseWidth > 0 && g_noiseHeight > 0 && !g_noisePixels.empty())
            SetDIBitsToDevice(dc, 0, 0, g_noiseWidth, g_noiseHeight, 0, 0, 0,
                              g_noiseHeight, g_noisePixels.data(), &bmi, DIB_RGB_COLORS);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_DESTROY) return 0;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct PaintWindow {
    HINSTANCE m_instance = GetModuleHandleW(nullptr);
    std::wstring m_class;
    HWND m_hwnd = nullptr;
    PaintWindow(int width, int height) {
        m_class = L"CLFCuaWin32CaptureProbe_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                  std::to_wstring(GetCurrentThreadId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = paintWndProc;
        wc.hInstance = m_instance;
        wc.lpszClassName = m_class.c_str();
        RegisterClassW(&wc);
        m_hwnd = CreateWindowExW(0, m_class.c_str(), L"capture-probe", WS_OVERLAPPEDWINDOW,
                                 80, 80, width + 40, height + 60, nullptr, nullptr, m_instance, nullptr);
        if (m_hwnd) {
            ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
            UpdateWindow(m_hwnd);
            InvalidateRect(m_hwnd, nullptr, TRUE);
            UpdateWindow(m_hwnd);
            Sleep(100);
        }
    }
    ~PaintWindow() {
        if (m_hwnd) DestroyWindow(m_hwnd);
        UnregisterClassW(m_class.c_str(), m_instance);
    }
};

struct NoiseWindow {
    HINSTANCE m_instance = GetModuleHandleW(nullptr);
    std::wstring m_class;
    HWND m_hwnd = nullptr;
    NoiseWindow(int width, int height) {
        m_class = L"CLFCuaWin32NoiseProbe_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                  std::to_wstring(GetCurrentThreadId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = noiseWndProc;
        wc.hInstance = m_instance;
        wc.lpszClassName = m_class.c_str();
        RegisterClassW(&wc);
        m_hwnd = CreateWindowExW(0, m_class.c_str(), L"noise-probe", WS_OVERLAPPEDWINDOW,
                                 80, 80, width + 40, height + 60, nullptr, nullptr, m_instance, nullptr);
        if (!m_hwnd) return;
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        g_noiseWidth = rc.right - rc.left;
        g_noiseHeight = rc.bottom - rc.top;
        g_noisePixels.resize(static_cast<std::size_t>(g_noiseWidth) * g_noiseHeight);
        std::uint32_t state = 0x12345678u;
        for (auto& pixel : g_noisePixels) {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            pixel = (state & 0x00FFFFFFu) | 0xFF000000u;   // opaque random RGB (incompressible)
        }
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(m_hwnd);
        InvalidateRect(m_hwnd, nullptr, TRUE);
        UpdateWindow(m_hwnd);
        Sleep(150);
    }
    ~NoiseWindow() {
        if (m_hwnd) DestroyWindow(m_hwnd);
        UnregisterClassW(m_class.c_str(), m_instance);
        g_noisePixels.clear();
    }
};

unsigned readBe32(const std::vector<std::uint8_t>& p, std::size_t at) {
    return (static_cast<unsigned>(p[at]) << 24) | (static_cast<unsigned>(p[at + 1]) << 16) |
           (static_cast<unsigned>(p[at + 2]) << 8) | static_cast<unsigned>(p[at + 3]);
}
} // namespace

suite qa_CLFCuaWin32Capture = [] {
    "真实 PrintWindow 客户区→PNG：合法签名/IHDR 尺寸=客户区/系统 GDI+ 可解码/像素颜色正确"_test = [] {
        PaintWindow window(320, 200);
        expect(window.m_hwnd != nullptr);
        if (!window.m_hwnd) return;
        RECT rc{};
        GetClientRect(window.m_hwnd, &rc);
        const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
        expect(cw > 0 && ch > 0);
        const auto shot = captureClientPng(window.m_hwnd);
        expect(shot.ok());
        if (!shot.ok()) return;
        expect(shot.m_sourceWidth == cw && shot.m_sourceHeight == ch);
        expect(shot.m_width == cw && shot.m_height == ch);
        expect(!shot.m_scaled);
        expect(shot.m_png.size() > 32u);
        static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        expect(std::equal(sig, sig + 8, shot.m_png.begin()));
        expect(std::string(shot.m_png.begin() + 12, shot.m_png.begin() + 16) == "IHDR");
        expect(readBe32(shot.m_png, 16) == static_cast<unsigned>(cw));
        expect(readBe32(shot.m_png, 20) == static_cast<unsigned>(ch));

        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        expect(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
        wchar_t tempPath[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempPath);
        const std::wstring file = std::wstring(tempPath) +
            L"clf_cua_capture_probe_" + std::to_wstring(GetCurrentProcessId()) + L".png";
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(shot.m_png.data()),
                      static_cast<std::streamsize>(shot.m_png.size()));
        }
        {
            Gdiplus::Bitmap decoded(file.c_str());
            expect(decoded.GetLastStatus() == Gdiplus::Ok);
            expect(static_cast<int>(decoded.GetWidth()) == cw);
            expect(static_cast<int>(decoded.GetHeight()) == ch);
            Gdiplus::Color color;
            expect(decoded.GetPixel(cw / 2, ch / 2, &color) == Gdiplus::Ok);
            expect(color.GetA() == 255);
            expect(color.GetR() == 12);
            expect(color.GetG() == 34);
            expect(color.GetB() == 56);
        }
        DeleteFileW(file.c_str());
        Gdiplus::GdiplusShutdown(token);
    };

    "截图前置：无效 HWND 不返假图；最小化客观失败 CUA_CAPTURE_FAILED 对应 Minimized"_test = [] {
        const auto invalid = captureClientPng(nullptr);
        expect(!invalid.ok() && invalid.m_status == CLFCuaCaptureStatus::InvalidWindow);
        expect(invalid.m_png.empty());
        PaintWindow window(200, 120);
        expect(window.m_hwnd != nullptr);
        if (!window.m_hwnd) return;
        ShowWindow(window.m_hwnd, SW_MINIMIZE);
        const auto minimized = captureClientPng(window.m_hwnd);
        expect(!minimized.ok());
        expect(minimized.m_status == CLFCuaCaptureStatus::Minimized);
        expect(minimized.m_png.empty());
    };
    "bounded：小图原尺寸不放大、预算内；大原图长边缩到≤1920且等比整数、GDI+可解码验色"_test = [] {
        PaintWindow tinyWindow(320, 200);
        expect(tinyWindow.m_hwnd != nullptr);
        if (!tinyWindow.m_hwnd) return;
        const auto s = captureClientPngBounded(tinyWindow.m_hwnd);
        expect(s.ok() && !s.m_scaled);
        expect(s.m_width == s.m_sourceWidth && s.m_height == s.m_sourceHeight);
        expect(s.m_png.size() <= kCaptureMaxPngBytes);

        PaintWindow large(2200, 1300);
        expect(large.m_hwnd != nullptr);
        if (!large.m_hwnd) return;
        const auto r = captureClientPngBounded(large.m_hwnd);
        expect(r.ok());
        if (!r.ok()) return;
        expect(r.m_sourceWidth > 1920);
        const auto expected = fitToLongEdge({r.m_sourceWidth, r.m_sourceHeight}, 1920);
        expect(r.m_scaled);
        expect(r.m_width == expected.m_width && r.m_height == expected.m_height);
        expect(std::max(r.m_width, r.m_height) <= 1920);
        expect(std::max(r.m_width, r.m_height) < std::max(r.m_sourceWidth, r.m_sourceHeight));
        expect(r.m_png.size() <= kCaptureMaxPngBytes);
        expect(readBe32(r.m_png, 16) == static_cast<unsigned>(r.m_width));
        expect(readBe32(r.m_png, 20) == static_cast<unsigned>(r.m_height));
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        expect(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
        IStream* stream = nullptr;
        const HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, r.m_png.size());
        void* dst = GlobalLock(global);
        std::memcpy(dst, r.m_png.data(), r.m_png.size());
        GlobalUnlock(global);
        expect(SUCCEEDED(CreateStreamOnHGlobal(global, FALSE, &stream)));
        {
            Gdiplus::Bitmap decoded(stream, FALSE);
            expect(decoded.GetLastStatus() == Gdiplus::Ok);
            expect(static_cast<int>(decoded.GetWidth()) == r.m_width);
            expect(static_cast<int>(decoded.GetHeight()) == r.m_height);
            Gdiplus::Color color;
            expect(decoded.GetPixel(r.m_width / 2, r.m_height / 2, &color) == Gdiplus::Ok);
            expect(color.GetA() == 255 && color.GetR() == 12 && color.GetG() == 34 && color.GetB() == 56);
        }
        if (stream) stream->Release();
        GlobalFree(global);
        Gdiplus::GdiplusShutdown(token);
    };
    "bounded：真实高熵窗口原始PNG>4MiB→按阶梯重编码直到≤4MiB、尺寸为候选档且像素有效"_test = [] {
        NoiseWindow noisy(1800, 1000);
        expect(noisy.m_hwnd != nullptr);
        if (!noisy.m_hwnd) return;
        const auto raw = captureClientPng(noisy.m_hwnd);
        expect(raw.m_status == CLFCuaCaptureStatus::TooLarge);
        expect(raw.m_png.empty());
        const auto bounded = captureClientPngBounded(noisy.m_hwnd);
        expect(bounded.ok());
        if (!bounded.ok()) return;
        expect(bounded.m_scaled);
        expect(bounded.m_png.size() <= kCaptureMaxPngBytes);
        expect(bounded.m_width < bounded.m_sourceWidth);
        expect(bounded.m_width <= 1536 && bounded.m_width >= 1024);
        const auto ladder = captureEncodeLadder({bounded.m_sourceWidth, bounded.m_sourceHeight});
        bool onLadder = false;
        for (const auto& candidate : ladder)
            if (candidate.m_width == bounded.m_width && candidate.m_height == bounded.m_height)
                onLadder = true;
        expect(onLadder);
        expect(readBe32(bounded.m_png, 16) == static_cast<unsigned>(bounded.m_width));
        expect(readBe32(bounded.m_png, 20) == static_cast<unsigned>(bounded.m_height));
        // 解码尺寸有效且中心 alpha 不透明（缩放输出确为有效 PNG）。
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        expect(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
        IStream* stream = nullptr;
        const HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, bounded.m_png.size());
        void* dst = GlobalLock(global);
        std::memcpy(dst, bounded.m_png.data(), bounded.m_png.size());
        GlobalUnlock(global);
        expect(SUCCEEDED(CreateStreamOnHGlobal(global, FALSE, &stream)));
        {
            Gdiplus::Bitmap decoded(stream, FALSE);
            expect(decoded.GetLastStatus() == Gdiplus::Ok);
            expect(static_cast<int>(decoded.GetWidth()) == bounded.m_width);
            expect(static_cast<int>(decoded.GetHeight()) == bounded.m_height);
            Gdiplus::Color color;
            expect(decoded.GetPixel(bounded.m_width / 2, bounded.m_height / 2, &color) == Gdiplus::Ok);
            expect(color.GetA() == 255);
        }
        if (stream) stream->Release();
        GlobalFree(global);
        Gdiplus::GdiplusShutdown(token);
    };

    "HT-03：合法纯黑客户区照常采集为有效 PNG（不做全零/低熵像素启发式拒绝）"_test = [] {
        g_paintColor = RGB(0, 0, 0);
        PaintWindow black(180, 110);
        expect(black.m_hwnd != nullptr);
        if (black.m_hwnd) {
            RECT rc{};
            GetClientRect(black.m_hwnd, &rc);
            const int cw = rc.right - rc.left;
            const int ch = rc.bottom - rc.top;
            const auto shot = captureClientPngBounded(black.m_hwnd);
            expect(shot.ok());
            if (shot.ok()) {
                expect(shot.m_png.size() > 32u);
                expect(shot.m_width == cw && shot.m_height == ch);
                static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
                expect(std::equal(sig, sig + 8, shot.m_png.begin()));
                Gdiplus::GdiplusStartupInput input;
                ULONG_PTR token = 0;
                expect(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
                IStream* stream = nullptr;
                const HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, shot.m_png.size());
                void* dst = GlobalLock(global);
                std::memcpy(dst, shot.m_png.data(), shot.m_png.size());
                GlobalUnlock(global);
                expect(SUCCEEDED(CreateStreamOnHGlobal(global, FALSE, &stream)));
                {
                    Gdiplus::Bitmap decoded(stream, FALSE);
                    expect(decoded.GetLastStatus() == Gdiplus::Ok);
                    expect(static_cast<int>(decoded.GetWidth()) == cw);
                    expect(static_cast<int>(decoded.GetHeight()) == ch);
                    Gdiplus::Color color;
                    expect(decoded.GetPixel(cw / 2, ch / 2, &color) == Gdiplus::Ok);
                    expect(color.GetA() == 255);
                    expect(color.GetR() == 0 && color.GetG() == 0 && color.GetB() == 0);
                }
                if (stream) stream->Release();
                GlobalFree(global);
                Gdiplus::GdiplusShutdown(token);
            }
        }
        g_paintColor = kProbeColor;
    };

    "HT-03：真实 DWM cloaked 窗口→captureClientPng/Bounded 均 Cloaked 失败且不返假图"_test = [] {
        PaintWindow window(200, 120);
        expect(window.m_hwnd != nullptr);
        if (!window.m_hwnd) return;
        int cloak = 1;
        expect(DwmSetWindowAttribute(window.m_hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak)) == S_OK);
        int cloaked = 0;
        expect(SUCCEEDED(DwmGetWindowAttribute(window.m_hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))));
        expect(cloaked != 0);
        const auto raw = captureClientPng(window.m_hwnd);
        expect(!raw.ok() && raw.m_status == CLFCuaCaptureStatus::Cloaked);
        expect(raw.m_png.empty());
        const auto bounded = captureClientPngBounded(window.m_hwnd);
        expect(!bounded.ok() && bounded.m_status == CLFCuaCaptureStatus::Cloaked);
        expect(bounded.m_png.empty());
    };
};

int main() {}
