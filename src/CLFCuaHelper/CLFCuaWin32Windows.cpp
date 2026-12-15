// CLFCuaWin32Windows.cpp — 真实 EnumWindows 顶层窗口枚举与严格 HWND 十六进制解析

#include "CLFCuaHelper/CLFCuaWin32Windows.hpp"

#ifdef _WIN32
#include <dwmapi.h>
#include <cwchar>

namespace CLF::CLFCua {

namespace {
struct EnumContext { std::vector<CLFCuaWindowInfo>* out; };

BOOL CALLBACK enumProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumContext*>(lp);
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
        return TRUE;
    const int length = GetWindowTextLengthW(hwnd);
    if (length <= 0) return TRUE;
    std::wstring title(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(hwnd, title.data(), length + 1);
    if (copied <= 0) return TRUE;
    title.resize(static_cast<std::size_t>(copied));
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    ctx->out->push_back({reinterpret_cast<std::uintptr_t>(hwnd), static_cast<std::uint32_t>(pid),
                         std::move(title)});
    return TRUE;
}
} // namespace

std::vector<CLFCuaWindowInfo> listTopLevelWindows() {
    std::vector<CLFCuaWindowInfo> out;
    EnumContext ctx{&out};
    EnumWindows(enumProc, reinterpret_cast<LPARAM>(&ctx));
    return out;
}

std::wstring formatWindowId(std::uintptr_t hwnd) {
    wchar_t buffer[32]{};
    std::swprintf(buffer, sizeof(buffer) / sizeof(buffer[0]), L"0x%llX",
                  static_cast<unsigned long long>(hwnd));
    return buffer;
}

std::optional<std::uintptr_t> parseWindowId(std::wstring_view text) {
    if (text.size() < 3 || text.size() > 18 || text[0] != L'0' ||
        (text[1] != L'x' && text[1] != L'X')) return std::nullopt;
    std::uintptr_t value = 0;
    for (std::size_t i = 2; i < text.size(); ++i) {
        wchar_t c = text[i];
        unsigned digit = 0;
        if (c >= L'0' && c <= L'9') digit = static_cast<unsigned>(c - L'0');
        else if (c >= L'a' && c <= L'f') digit = static_cast<unsigned>(c - L'a' + 10);
        else if (c >= L'A' && c <= L'F') digit = static_cast<unsigned>(c - L'A' + 10);
        else return std::nullopt;
        value = (value << 4) | digit;
    }
    if (value == 0) return std::nullopt;
    return value;
}

std::optional<CLFCuaLeafHit> hitTestDescendant(HWND root, int clientX, int clientY) {
    if (root == nullptr || !IsWindow(root)) return std::nullopt;
    RECT rc{};
    if (!GetClientRect(root, &rc) || clientX < 0 || clientY < 0 ||
        clientX >= rc.right - rc.left || clientY >= rc.bottom - rc.top) return std::nullopt;
    POINT screen{clientX, clientY};
    if (!ClientToScreen(root, &screen)) return std::nullopt;
    HWND current = root;
    for (int depth = 0; depth < 64; ++depth) {
        POINT local = screen;
        if (!ScreenToClient(current, &local)) return std::nullopt;
        HWND child = ChildWindowFromPointEx(current, local,
            CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (child == nullptr || child == current) break;
        current = child;
    }
    POINT leaf = screen;
    if (!ScreenToClient(current, &leaf)) return std::nullopt;
    return CLFCuaLeafHit{reinterpret_cast<std::uintptr_t>(current), leaf.x, leaf.y};
}

} // namespace CLF::CLFCua
#endif
