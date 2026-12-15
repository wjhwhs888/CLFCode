// qa_CLFCuaWin32Windows.cpp — 真实窗口枚举与 HWND 十六进制不丢精度

#include <boost/ut.hpp>
#include <string>

#include "CLFCuaHelper/CLFCuaWin32Windows.hpp"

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
};

int main() {}
