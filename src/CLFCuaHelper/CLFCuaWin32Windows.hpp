// CLFCuaWin32Windows.hpp — CUA helper 顶层窗口枚举/窗口 id 十六进制转换（设计 §6.2；C-low）

#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace CLF::CLFCua {

struct CLFCuaWindowInfo {
    std::uintptr_t m_hwnd = 0;
    std::uint32_t m_pid = 0;
    std::wstring m_title;
};

// 枚举可见、非 cloaked、有标题的顶层窗口；仅供 list_windows 候选展示。
std::vector<CLFCuaWindowInfo> listTopLevelWindows();
std::wstring formatWindowId(std::uintptr_t hwnd);       // 0x + 大写十六进制
std::optional<std::uintptr_t> parseWindowId(std::wstring_view text);   // 严格 0x/0X+hex，非零

struct CLFCuaLeafHit {
    std::uintptr_t m_hwnd = 0;
    int m_x = 0;              // 相对叶窗口客户区坐标
    int m_y = 0;
};
// 从已确认 root 向下用 ChildWindowFromPointEx 命中后代（仅 root 树内；全局 WindowFromPoint 禁用）。
// root客户区外/无效窗口→nullopt；没有子窗命中→root自身+原坐标。
std::optional<CLFCuaLeafHit> hitTestDescendant(HWND root, int clientX, int clientY);

} // namespace CLF::CLFCua
#endif
