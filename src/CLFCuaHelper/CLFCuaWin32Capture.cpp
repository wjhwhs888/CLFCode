// CLFCuaWin32Capture.cpp — 真实 PrintWindow 客户区截图 + GDI+ PNG（系统自带）

#include "CLFCuaHelper/CLFCuaWin32Capture.hpp"

#ifdef _WIN32
#include <gdiplus.h>
#include <objidl.h>
#include <algorithm>
#include <cstring>
#include <string>

#include "CLFCuaHelper/CLFCuaHelperCore.hpp"

namespace CLF::CLFCua {

namespace {

bool pngEncoderClsid(CLSID& out) {
    UINT count = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&count, &size) != Gdiplus::Ok || size == 0) return false;
    std::vector<std::uint8_t> buffer(size);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
    if (Gdiplus::GetImageEncoders(count, size, encoders) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < count; ++i) {
        if (encoders[i].MimeType != nullptr &&
            std::wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            out = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

struct GdiplusScope {
    ULONG_PTR m_token = 0;
    bool m_ok = false;
    GdiplusScope() {
        Gdiplus::GdiplusStartupInput input;
        m_ok = Gdiplus::GdiplusStartup(&m_token, &input, nullptr) == Gdiplus::Ok;
    }
    ~GdiplusScope() { if (m_ok) Gdiplus::GdiplusShutdown(m_token); }
};

CLFCuaCapture fail(CLFCuaCaptureStatus status, DWORD lastError = 0) {
    CLFCuaCapture c;
    c.m_status = status;
    c.m_lastError = lastError;
    return c;
}

} // namespace

CLFCuaCapture captureClientPng(HWND hwnd) {
    if (hwnd == nullptr || !IsWindow(hwnd)) return fail(CLFCuaCaptureStatus::InvalidWindow);
    if (IsIconic(hwnd)) return fail(CLFCuaCaptureStatus::Minimized);
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return fail(CLFCuaCaptureStatus::ZeroClient, GetLastError());
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return fail(CLFCuaCaptureStatus::ZeroClient);
    CLFCuaCapture result;
    result.m_sourceWidth = result.m_width = width;
    result.m_sourceHeight = result.m_height = height;

    HDC screen = GetDC(nullptr);
    if (!screen) return fail(CLFCuaCaptureStatus::PrintFailed, GetLastError());
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;   // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = memory ? CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!memory || !dib || !bits) {
        if (dib) DeleteObject(dib);
        if (memory) DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return fail(CLFCuaCaptureStatus::PrintFailed, GetLastError());
    }
    HGDIOBJ old = SelectObject(memory, dib);
    SetLastError(0);
    const BOOL printed = PrintWindow(hwnd, memory, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    const DWORD printError = printed ? 0 : GetLastError();
    if (old) SelectObject(memory, old);
    if (!printed) {
        DeleteObject(dib); DeleteDC(memory); ReleaseDC(nullptr, screen);
        return fail(CLFCuaCaptureStatus::PrintFailed, printError);
    }
    // DIB 的 alpha 位不可靠；统一置不透明白，像素内容不变。
    auto* pixels = static_cast<std::uint8_t*>(bits);
    for (std::size_t i = 3; i < static_cast<std::size_t>(width) * height * 4; i += 4)
        pixels[i] = 0xFF;

    {
        GdiplusScope gdip;
        if (!gdip.m_ok) {
            DeleteObject(dib); DeleteDC(memory); ReleaseDC(nullptr, screen);
            return fail(CLFCuaCaptureStatus::EncodeFailed);
        }
        Gdiplus::Bitmap bitmap(dib, nullptr);
        if (bitmap.GetLastStatus() != Gdiplus::Ok) {
            DeleteObject(dib); DeleteDC(memory); ReleaseDC(nullptr, screen);
            return fail(CLFCuaCaptureStatus::EncodeFailed);
        }
        CLSID clsid{};
        if (!pngEncoderClsid(clsid)) {
            DeleteObject(dib); DeleteDC(memory); ReleaseDC(nullptr, screen);
            return fail(CLFCuaCaptureStatus::EncodeFailed);
        }
        IStream* stream = nullptr;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || stream == nullptr) {
            DeleteObject(dib); DeleteDC(memory); ReleaseDC(nullptr, screen);
            return fail(CLFCuaCaptureStatus::EncodeFailed);
        }
        const auto saved = bitmap.Save(stream, &clsid, nullptr);
        bool copied = false;
        if (saved == Gdiplus::Ok) {
            STATSTG stat{};
            LARGE_INTEGER zero{};
            if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) &&
                SUCCEEDED(stream->Seek(zero, STREAM_SEEK_SET, nullptr)) &&
                stat.cbSize.QuadPart > 0 && stat.cbSize.QuadPart <= 64ull * 1024 * 1024) {
                result.m_png.resize(static_cast<std::size_t>(stat.cbSize.QuadPart));
                ULONG got = 0;
                copied = SUCCEEDED(stream->Read(result.m_png.data(),
                                                static_cast<ULONG>(result.m_png.size()), &got)) &&
                         got == result.m_png.size();
            }
        }
        stream->Release();
        DeleteObject(dib); DeleteDC(memory); ReleaseDC(nullptr, screen);
        if (!copied) return fail(CLFCuaCaptureStatus::EncodeFailed);
    }
    if (!withinPngBudget(result.m_png.size())) return fail(CLFCuaCaptureStatus::TooLarge);
    result.m_status = CLFCuaCaptureStatus::Ok;
    return result;
}

} // namespace CLF::CLFCua
#endif
