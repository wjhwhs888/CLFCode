// CLFCuaWin32Input.hpp — CUA helper 真实窗口消息投递（设计 v1.1 §6.4；C-low）
// 仅同步有界 SendMessageTimeoutW(SMTO_ABORTIFHUNG|SMTO_BLOCK)，无 PostMessage/SendInput。
// 本切片是低层投递原语；叶窗口解析/取消清理/完整 helper 服务端仍未接入。

#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "CLFCuaHelper/CLFCuaInputPlan.hpp"

namespace CLF::CLFCua {

struct CLFCuaSendOutcome {
    bool m_ok = false;
    int m_processed = 0;                 // 已成功返回的消息数（含最后失败前）
    DWORD m_lastError = 0;               // SendMessageTimeoutW 失败时 GetLastError；取消为 ERROR_CANCELLED
    bool m_cancelled = false;
    bool m_timedOut = false;
};

// 顺序投递；每条用 perEventTimeoutMs（默认 T_e=250ms）。取消/失败立即停发后续消息。
// 不自行发送 up/清理（调用方据计划释放，后续 helper worker 实现并真实测试）。
CLFCuaSendOutcome sendInputMessagesBounded(HWND hwnd,
                                           const std::vector<CLFCuaInputMessage>& messages,
                                           DWORD perEventTimeoutMs = 250,
                                           const std::atomic_bool* cancel = nullptr);

} // namespace CLF::CLFCua
#endif
