// qa_CLFCuaWin32Windows.cpp — 真实窗口枚举与 HWND 十六进制不丢精度

#include <boost/ut.hpp>
#include <algorithm>
#include <string>

#include "CLFCuaHelper/CLFCuaWin32Windows.hpp"
#include <dwmapi.h>

using namespace boost::ut;
using namespace CLF::CLFCua;

suite qa_CLFCuaWin32Windows = [] {
    "真实自建可见顶层窗口出现在 listTopLevelWindows；id/pid/title 正确且 cloaked 隐藏项过滤"_test = [] {
        const auto cls = L"CLFCuaWinListProbe_" + std::to_wstring(GetCurrentProcessId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HWND hwnd = CreateWindowExW(0, cls.c_str(), L"CLF CUA 窗口枚举探针", WS_OVERLAPPEDWINDOW,
                                    40, 40, 260, 140, nullptr, nullptr, wc.hInstance, nullptr);
        expect(hwnd != nullptr);
        if (hwnd) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            UpdateWindow(hwnd);
            Sleep(80);
            const auto list = listTopLevelWindows();
            bool found = false;
            for (const auto& w : list) {
                if (w.m_hwnd == reinterpret_cast<std::uintptr_t>(hwnd)) {
                    found = true;
                    expect(w.m_pid == GetCurrentProcessId());
                    expect(w.m_title == L"CLF CUA 窗口枚举探针");
                    expect(w.m_clientWidth > 0 && w.m_clientHeight > 0);
                    expect(!w.m_minimized);
                    expect(!w.m_app.empty());
                }
            }
            expect(found);
            DestroyWindow(hwnd);
        }
        UnregisterClassW(cls.c_str(), GetModuleHandleW(nullptr));
    };
    "formatWindowId/parseWindowId：0x十六进制完整往返、大小写、拒绝前导垃圾/空/零/溢出"_test = [] {
        for (std::uintptr_t v : {static_cast<std::uintptr_t>(1), static_cast<std::uintptr_t>(0x1234ABCDull),
                                  static_cast<std::uintptr_t>(0x7FFEFFFFFFFFFFFEull)}) {
            const auto text = formatWindowId(v);
            expect(text.rfind(L"0x", 0) == 0);
            const auto parsed = parseWindowId(text);
            expect(parsed.has_value() && *parsed == v);
        }
        expect(parseWindowId(L"0x1aB").value() == 0x1ABu);
        expect(parseWindowId(L"0X10").value() == 0x10u);
        for (const wchar_t* bad : {L"", L"0x", L"0x0", L"1234", L" 0x1", L"0x1 ", L"0xG",
                                   L"+0x1", L"0x123456789012345678"}) {
            expect(!parseWindowId(bad).has_value());
        }
    };
    "hitTestDescendant：真实父子EDIT命中返回叶HWND与客户区偏移；根区域返回root；越界/无效拒绝"_test = [] {
        const auto cls = L"CLFCuaHitProbe_" + std::to_wstring(GetCurrentProcessId());
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = inst; wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HWND parent = CreateWindowExW(0, cls.c_str(), L"hit parent", WS_OVERLAPPEDWINDOW,
                                      50, 50, 360, 240, nullptr, nullptr, inst, nullptr);
        expect(parent != nullptr);
        if (parent) {
            HWND edit = CreateWindowExW(0, L"EDIT", L"child", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                        10, 20, 120, 30, parent, nullptr, inst, nullptr);
            expect(edit != nullptr);
            ShowWindow(parent, SW_SHOWNOACTIVATE); UpdateWindow(parent); Sleep(80);
            const auto inChild = hitTestDescendant(parent, 35, 27);
            expect(inChild.has_value());
            if (inChild && edit) {
                expect(inChild->m_hwnd == reinterpret_cast<std::uintptr_t>(edit));
                expect(inChild->m_x == 25 && inChild->m_y == 7);
            }
            // 多层嵌套：parent→container(180,100)→EDIT(5,6)，root点(193,115)应到叶(8,9)。
            HWND container = CreateWindowExW(0, cls.c_str(), L"", WS_CHILD | WS_VISIBLE,
                                             180, 100, 150, 100, parent, nullptr, inst, nullptr);
            HWND grand = container ? CreateWindowExW(0, L"EDIT", L"grand", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                                     5, 6, 80, 24, container, nullptr, inst, nullptr) : nullptr;
            expect(container != nullptr && grand != nullptr);
            if (grand) {
                UpdateWindow(parent);
                const auto deep = hitTestDescendant(parent, 193, 115);
                expect(deep.has_value());
                if (deep) {
                    expect(deep->m_hwnd == reinterpret_cast<std::uintptr_t>(grand));
                    expect(deep->m_x == 8 && deep->m_y == 9);
                }
            }
            const auto onRoot = hitTestDescendant(parent, 2, 2);
            expect(onRoot.has_value() && onRoot->m_hwnd == reinterpret_cast<std::uintptr_t>(parent));
            expect(onRoot && onRoot->m_x == 2 && onRoot->m_y == 2);
            expect(!hitTestDescendant(parent, -1, 0).has_value());
            expect(!hitTestDescendant(parent, 99999, 0).has_value());
            expect(!hitTestDescendant(nullptr, 0, 0).has_value());
            DestroyWindow(parent);
        }
        UnregisterClassW(cls.c_str(), inst);
    };
    "hitTestDescendant：不可见/禁用/透明子窗被跳过，不误投递；可命中兄弟不被遮挡误判"_test = [] {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        HWND parent = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 50, 50, 420, 260,
                                      nullptr, nullptr, inst, nullptr);
        expect(parent != nullptr);
        if (!parent) return;
        HWND hidden = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 5, 5, 60, 30, parent, nullptr, inst, nullptr);
        HWND disabled = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_DISABLED,
                                        80, 5, 60, 30, parent, nullptr, inst, nullptr);
        HWND transparent = CreateWindowExW(WS_EX_TRANSPARENT, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                            150, 5, 60, 30, parent, nullptr, inst, nullptr);
        ShowWindow(parent, SW_SHOWNOACTIVATE); UpdateWindow(parent); Sleep(80);
        expect(hidden && disabled && transparent);
        for (const POINT pt : {POINT{10, 10}, POINT{90, 10}, POINT{160, 10}}) {
            const auto hit = hitTestDescendant(parent, pt.x, pt.y);
            expect(hit.has_value() && hit->m_hwnd == reinterpret_cast<std::uintptr_t>(parent));
            expect(hit && hit->m_x == pt.x && hit->m_y == pt.y);
        }
        DestroyWindow(parent);
    };

    "HT-02 纯函数：标题按 Unicode 码点截断≤200 不拆代理对；系统外壳类过滤"_test = [] {
        expect(kMaxWindowTitleChars == 200u && kMaxListedWindows == 100u);
        const std::wstring longAscii(250, L'T');
        const std::wstring truncated = truncateWindowTitle(longAscii);
        expect(truncated.size() == kMaxWindowTitleChars);
        expect(truncated == std::wstring(200, L'T'));
        expect(truncateWindowTitle(L"exact", 5) == L"exact");
        expect(truncateWindowTitle(L"exact", 0).empty());

        std::wstring mixed(199, L'a');
        mixed.push_back(static_cast<wchar_t>(0xD83D));
        mixed.push_back(static_cast<wchar_t>(0xDE00));
        mixed += L"tail";
        const std::wstring cut = truncateWindowTitle(mixed);
        expect(cut.size() == 201u); // 199 ASCII + 1 代理对(2 wchar) = 200 码点
        expect(cut[199] == static_cast<wchar_t>(0xD83D) && cut[200] == static_cast<wchar_t>(0xDE00));
        expect(cut.find(L"tail") == std::wstring::npos);

        for (const wchar_t* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd",
                                     L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow"}) {
            expect(isSystemShellWindowClass(shell));
        }
        for (const wchar_t* normal : {L"Notepad", L"ApplicationFrameWindow", L"Chrome_WidgetWin_1",
                                      L"CLFCuaWinListProbe", L""}) {
            expect(!isSystemShellWindowClass(normal));
        }
    };

    "HT-02 真实枚举：隐藏/零客户区过滤、超长标题截断、app/client尺寸元数据、无 shell 类泄漏"_test = [] {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        const auto cls = L"CLFCuaWinMetaProbe_" + std::to_wstring(GetCurrentProcessId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = inst;
        wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        const std::wstring longTitle(230, L'T');
        HWND visible = CreateWindowExW(0, cls.c_str(), longTitle.c_str(), WS_OVERLAPPEDWINDOW,
                                       40, 40, 260, 140, nullptr, nullptr, inst, nullptr);
        HWND hidden = CreateWindowExW(0, cls.c_str(), L"CLFCuaHiddenWindow", WS_OVERLAPPEDWINDOW,
                                      40, 40, 180, 100, nullptr, nullptr, inst, nullptr);
        HWND zero = CreateWindowExW(WS_EX_NOACTIVATE, cls.c_str(), L"CLFCuaZeroClientWindow", WS_POPUP,
                                    30, 30, 0, 0, nullptr, nullptr, inst, nullptr);
        expect(visible != nullptr && hidden != nullptr && zero != nullptr);
        if (visible && hidden && zero) {
            ShowWindow(visible, SW_SHOWNOACTIVATE);
            ShowWindow(zero, SW_SHOWNOACTIVATE);
            UpdateWindow(visible);
            RECT zeroRect{};
            GetClientRect(zero, &zeroRect);
            if (zeroRect.right - zeroRect.left > 0 || zeroRect.bottom - zeroRect.top > 0)
                SetWindowPos(zero, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            ShowWindow(hidden, SW_HIDE);
            Sleep(80);

            bool foundVisible = false;
            bool foundHidden = false;
            bool foundZero = false;
            const auto list = listTopLevelWindows();
            for (const auto& w : list) {
                const HWND hwnd = reinterpret_cast<HWND>(w.m_hwnd);
                wchar_t clsName[256]{};
                const int clsLen = GetClassNameW(hwnd, clsName, 256);
                expect(clsLen > 0);
                expect(!isSystemShellWindowClass(std::wstring_view(clsName, static_cast<std::size_t>(clsLen))));
                std::size_t codePoints = 0;
                for (std::size_t i = 0; i < w.m_title.size(); ++i) {
                    const wchar_t c = w.m_title[i];
                    if (c >= 0xDC00 && c <= 0xDFFF && i > 0 && w.m_title[i - 1] >= 0xD800 &&
                        w.m_title[i - 1] <= 0xDBFF) continue;
                    ++codePoints;
                }
                expect(codePoints <= kMaxWindowTitleChars);
                if (hwnd == visible) {
                    foundVisible = true;
                    expect(w.m_pid == GetCurrentProcessId());
                    expect(w.m_title.size() == 200u && w.m_title == longTitle.substr(0, 200));
                    expect(w.m_clientWidth > 0 && w.m_clientHeight > 0);
                    expect(!w.m_minimized);
                    expect(!w.m_app.empty());
                    expect(w.m_app.find(L"qa_CLFCuaWin32Windows") != std::wstring::npos);
                }
                if (hwnd == hidden) foundHidden = true;
                if (hwnd == zero) foundZero = true;
            }
            expect(foundVisible);
            expect(!foundHidden);
            expect(!foundZero);
        }
        if (visible) DestroyWindow(visible);
        if (hidden) DestroyWindow(hidden);
        if (zero) DestroyWindow(zero);
        UnregisterClassW(cls.c_str(), inst);
    };

    "HT-02 真实枚举：>100 个可见窗口按 Z 序最多返回100条"_test = [] {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        const auto cls = L"CLFCuaWinCapProbe_" + std::to_wstring(GetCurrentProcessId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = inst;
        wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        std::vector<HWND> created;
        created.reserve(105);
        for (int i = 0; i < 105; ++i) {
            const std::wstring title = L"CLFCuaCapWindow_" + std::to_wstring(i);
            HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                     cls.c_str(), title.c_str(),
                                     WS_POPUP, (i % 15) * 12, (i / 15) * 10, 70, 32,
                                     nullptr, nullptr, inst, nullptr);
            if (h) {
                ShowWindow(h, SW_SHOWNOACTIVATE);   // 可见枚举对象，但不抢前台
                created.push_back(h);
            }
        }
        expect(created.size() == 105u);
        Sleep(80);
        const auto list = listTopLevelWindows();
        expect(list.size() == kMaxListedWindows);
        const auto contains = [&](HWND h) {
            return std::any_of(list.begin(), list.end(), [&](const CLFCuaWindowInfo& w) {
                return w.m_hwnd == reinterpret_cast<std::uintptr_t>(h);
            });
        };
        if (created.size() == 105u) {
            expect(contains(created.back()));
            expect(!contains(created.front())); // 105 个自建可见窗口中最早的必在前100之外
        }
        std::size_t ownCount = 0;
        for (const auto& w : list) {
            if (std::any_of(created.begin(), created.end(), [&](HWND h) {
                    return w.m_hwnd == reinterpret_cast<std::uintptr_t>(h);
                })) ++ownCount;
        }
        expect(ownCount > 0u && ownCount <= kMaxListedWindows);
        for (HWND h : created) DestroyWindow(h);
        UnregisterClassW(cls.c_str(), inst);
    };

    "HT-02 真实 DWM cloaked 顶层窗口被 listTopLevelWindows 过滤（不误列也不误拒正常窗）"_test = [] {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        const auto cls = L"CLFCuaWinCloakProbe_" + std::to_wstring(GetCurrentProcessId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = inst;
        wc.lpszClassName = cls.c_str();
        RegisterClassW(&wc);
        HWND h = CreateWindowExW(0, cls.c_str(), L"CLFCuaCloakedVisibleWindow", WS_OVERLAPPEDWINDOW,
                                 50, 50, 260, 140, nullptr, nullptr, inst, nullptr);
        expect(h != nullptr);
        if (h) {
            ShowWindow(h, SW_SHOWNOACTIVATE);
            UpdateWindow(h);
            int cloak = 1;
            expect(DwmSetWindowAttribute(h, DWMWA_CLOAK, &cloak, sizeof(cloak)) == S_OK);
            int cloaked = 0;
            expect(SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))));
            expect(cloaked != 0);
            Sleep(60);
            const auto list = listTopLevelWindows();
            const bool listed = std::any_of(list.begin(), list.end(), [&](const CLFCuaWindowInfo& w) {
                return w.m_hwnd == reinterpret_cast<std::uintptr_t>(h);
            });
            expect(!listed);
            DestroyWindow(h);
        }
        UnregisterClassW(cls.c_str(), inst);
    };
};

int main() {}
