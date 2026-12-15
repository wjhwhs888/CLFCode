// CLFCuaWin32Capture.hpp — CUA helper 客户区截图 + PNG 编码原语（设计 §6.3；C-low）
// 本切片：真实 PrintWindow(PW_CLIENTONLY|PW_RENDERFULLCONTENT) 到 32bpp DIB，
// 用系统 GDI+ 编码 PNG 到内存。captureClientPngBounded 实现长边≤1920与4MiB阶梯重编码；
// 尚未实现临时文件清理、
// cloaked(需 Dwm) 完整判定与 helper.exe 协议服务。

#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <vector>

namespace CLF::CLFCua {

enum class CLFCuaCaptureStatus {
    Ok, InvalidWindow, ZeroClient, Minimized, Cloaked, PrintFailed, EncodeFailed, TooLarge
};

struct CLFCuaCapture {
    CLFCuaCaptureStatus m_status = CLFCuaCaptureStatus::InvalidWindow;
    DWORD m_lastError = 0;
    int m_sourceWidth = 0;
    int m_sourceHeight = 0;
    int m_width = 0;
    int m_height = 0;
    bool m_scaled = false;
    std::vector<std::uint8_t> m_png;
    bool ok() const { return m_status == CLFCuaCaptureStatus::Ok; }
};

// 仅目标窗口客户区；PrintWindow 失败/尺寸不符/最小化/零客户区返回失败且不返假图。
// 不做全零/低熵启发式拒绝（合法纯黑保留）；当前只原始 PNG，不缩放；
// PNG > 4 MiB 返回 TooLarge（调用方后续用 captureEncodeLadder 重编码）。
CLFCuaCapture captureClientPng(HWND hwnd);

// 设计§6.3 完整编码预算：先缩到长边≤1920（不放大、向下取整）；若仍>4MiB按
// captureEncodeLadder 的1536/1280/1024档等比重编码；仍超限→TooLarge。
// m_sourceWidth/Height保留原客户区，m_width/Height为最终发送图，m_scaled表示是否缩小。
CLFCuaCapture captureClientPngBounded(HWND hwnd);

} // namespace CLF::CLFCua
#endif
