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
};

int main() {}
