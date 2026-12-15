// qa_CLFCuaWin32Capture.cpp — 真实自建 Win32 窗口 PrintWindow 客户区 → PNG 探针

#include <boost/ut.hpp>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <string>
#include <vector>

#include "CLFCuaHelper/CLFCuaWin32Capture.hpp"
#include <gdiplus.h>

using namespace boost::ut;
using namespace CLF::CLFCua;

namespace {
constexpr COLORREF kProbeColor = RGB(12, 34, 56);

LRESULT CALLBACK paintWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        HBRUSH brush = CreateSolidBrush(kProbeColor);
        FillRect(dc, &rc, brush);
        DeleteObject(brush);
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
};

int main() {}
