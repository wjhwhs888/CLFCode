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

} // namespace CLF::CLFCua
#endif
