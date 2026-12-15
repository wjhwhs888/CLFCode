// CLFCuaWin32Input.cpp — 真实 SendMessageTimeoutW 有界投递

#include "CLFCuaHelper/CLFCuaWin32Input.hpp"

#ifdef _WIN32

namespace CLF::CLFCua {

CLFCuaSendOutcome sendInputMessagesBounded(HWND hwnd,
                                           const std::vector<CLFCuaInputMessage>& messages,
                                           DWORD perEventTimeoutMs,
                                           const std::atomic_bool* cancel) {
    CLFCuaSendOutcome outcome;
    if (hwnd == nullptr || !IsWindow(hwnd)) {
        outcome.m_lastError = ERROR_INVALID_WINDOW_HANDLE;
        return outcome;
    }
    if (perEventTimeoutMs == 0) perEventTimeoutMs = 1;
    for (const auto& message : messages) {
        if (cancel != nullptr && cancel->load(std::memory_order_acquire)) {
            outcome.m_cancelled = true;
            outcome.m_lastError = ERROR_CANCELLED;
            return outcome;
        }
        DWORD_PTR result = 0;
        const UINT msg = static_cast<UINT>(message.m_message);
        const auto sent = SendMessageTimeoutW(hwnd, msg,
                                              static_cast<WPARAM>(message.m_wParam),
                                              static_cast<LPARAM>(message.m_lParam),
                                              SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                              perEventTimeoutMs, &result);
        if (sent == 0) {
            outcome.m_lastError = GetLastError();
            outcome.m_timedOut = outcome.m_lastError == ERROR_TIMEOUT;
            return outcome;
        }
        (void)result;
        ++outcome.m_processed;
    }
    outcome.m_ok = true;
    return outcome;
}

} // namespace CLF::CLFCua

#endif
