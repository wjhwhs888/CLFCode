// qa_CLFCuaWin32Input.cpp — C-low 真实 Win32 有界投递探针（自建测试窗口，无外部目标）

#include <boost/ut.hpp>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "CLFCuaHelper/CLFCuaWin32Input.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;

namespace {

struct Recorded { UINT msg; WPARAM wp; LPARAM lp; };
std::vector<Recorded> g_recorded;
HANDLE g_charSignal = nullptr;

LRESULT CALLBACK probeWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
        msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP ||
        msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP ||
        msg == WM_CHAR || msg == WM_KEYDOWN || msg == WM_KEYUP ||
        msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
        g_recorded.push_back({msg, wp, lp});
        if (msg == WM_CHAR) {
            if (g_charSignal != nullptr && wp == 'A') { Sleep(50); SetEvent(g_charSignal); Sleep(50); }
            return 0;
        }
    }
    if (msg == WM_DESTROY) return 0;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct ProbeWindow {
    HINSTANCE m_instance = GetModuleHandleW(nullptr);
    std::wstring m_class;
    HWND m_hwnd = nullptr;
    ProbeWindow() {
        m_class = L"CLFCuaWin32InputProbe_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                  std::to_wstring(GetCurrentThreadId());
        WNDCLASSW wc{};
        wc.lpfnWndProc = probeWndProc;
        wc.hInstance = m_instance;
        wc.lpszClassName = m_class.c_str();
        RegisterClassW(&wc);
        m_hwnd = CreateWindowExW(0, m_class.c_str(), L"", WS_OVERLAPPEDWINDOW,
                                 0, 0, 320, 240, nullptr, nullptr, m_instance, nullptr);
        g_recorded.clear();
    }
    ~ProbeWindow() {
        if (m_hwnd) DestroyWindow(m_hwnd);
        UnregisterClassW(m_class.c_str(), m_instance);
    }
};

} // namespace

suite qa_CLFCuaWin32Input = [] {
    "真实 SendMessageTimeoutW：click 双击、type_text、press_key、scroll 顺序/参数往返"_test = [] {
        ProbeWindow probe;
        expect(probe.m_hwnd != nullptr);
        if (!probe.m_hwnd) return;

        const auto click = planClick(CLFMouseButton::Left, 2, 7, 9);
        const auto oc = sendInputMessagesBounded(probe.m_hwnd, click.m_messages);
        expect(oc.m_ok && !oc.m_timedOut && oc.m_processed == 4);
        expect(g_recorded.size() == 4u);
        expect(g_recorded[0].msg == WM_LBUTTONDOWN && g_recorded[0].wp == MK_LBUTTON);
        expect(g_recorded[1].msg == WM_LBUTTONUP && g_recorded[1].wp == 0u);
        expect(g_recorded[2].msg == WM_LBUTTONDBLCLK && g_recorded[2].wp == MK_LBUTTON);
        expect(g_recorded[3].msg == WM_LBUTTONUP);
        for (const auto& r : g_recorded) expect(r.lp == MAKELPARAM(7, 9));

        g_recorded.clear();
        const auto text = planTypeText("Hi你");
        const auto ot = sendInputMessagesBounded(probe.m_hwnd, text.m_messages);
        expect(ot.m_ok && ot.m_processed == 3);
        expect(g_recorded.size() == 3u);
        expect(g_recorded[0].msg == WM_CHAR && g_recorded[0].wp == 'H');
        expect(g_recorded[1].msg == WM_CHAR && g_recorded[1].wp == 'i');
        expect(g_recorded[2].msg == WM_CHAR && g_recorded[2].wp == 0x4F60u);

        g_recorded.clear();
        const auto key = planPressKey("Delete");
        const auto ok = sendInputMessagesBounded(probe.m_hwnd, key.m_messages);
        expect(ok.m_ok && ok.m_processed == 2);
        expect(g_recorded.size() == 2u);
        expect(g_recorded[0].msg == WM_KEYDOWN && g_recorded[0].wp == VK_DELETE);
        expect((g_recorded[0].lp & (1ll << 24)) != 0);
        expect(g_recorded[1].msg == WM_KEYUP && g_recorded[1].wp == VK_DELETE);

        g_recorded.clear();
        const auto scroll = planScroll(0, 2, -5, 40);
        const auto os = sendInputMessagesBounded(probe.m_hwnd, scroll.m_messages);
        expect(os.m_ok && os.m_processed == 1);
        expect(g_recorded.size() == 1u && g_recorded[0].msg == WM_MOUSEWHEEL);
        expect(static_cast<short>(HIWORD(g_recorded[0].wp)) == 240);
        expect(g_recorded[0].lp == MAKELPARAM(-5, 40));
    };

    "真实内置 Edit：同步 WM_CHAR 确实改变控件文本（非仅消息记录）"_test = [] {
        ProbeWindow probe;
        expect(probe.m_hwnd != nullptr);
        if (!probe.m_hwnd) return;
        HWND edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    0, 0, 200, 30, probe.m_hwnd, nullptr,
                                    GetModuleHandleW(nullptr), nullptr);
        expect(edit != nullptr);
        if (!edit) return;
        const auto text = planTypeText("Hi你");
        const auto out = sendInputMessagesBounded(edit, text.m_messages);
        expect(out.m_ok && out.m_processed == 3);
        wchar_t buffer[32]{};
        const int n = GetWindowTextW(edit, buffer, 32);
        expect(n == 3);
        expect(std::wstring(buffer) == L"Hi\u4F60");
    };

    "投递前置：非法 HWND 明确错误；已置取消旗标零投递；空计划成功零消息"_test = [] {
        const auto plan = planTypeText("x");
        const auto bad = sendInputMessagesBounded(nullptr, plan.m_messages);
        expect(!bad.m_ok && bad.m_processed == 0 && bad.m_lastError == ERROR_INVALID_WINDOW_HANDLE);
        ProbeWindow probe;
        expect(probe.m_hwnd != nullptr);
        if (!probe.m_hwnd) return;
        std::atomic_bool cancel{true};
        const auto c = sendInputMessagesBounded(probe.m_hwnd, plan.m_messages, 250, &cancel);
        expect(!c.m_ok && c.m_cancelled && c.m_processed == 0 && c.m_lastError == ERROR_CANCELLED);
        expect(g_recorded.empty());
        const auto empty = sendInputMessagesBounded(probe.m_hwnd, {});
        expect(empty.m_ok && empty.m_processed == 0);
    };
    "真实取消旗标：首字符处理中由另一线程置位→只处理1个，立即停发后续并报ERROR_CANCELLED"_test = [] {
        ProbeWindow probe;
        expect(probe.m_hwnd != nullptr);
        if (!probe.m_hwnd) return;
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        expect(ev != nullptr);
        if (!ev) return;
        g_charSignal = ev;
        std::atomic_bool cancel{false};
        const auto text = planTypeText("ABCDE");
        std::thread watcher([&]() { WaitForSingleObject(ev, 2000); cancel.store(true); });
        const auto out = sendInputMessagesBounded(probe.m_hwnd, text.m_messages, 250, &cancel);
        watcher.join();
        g_charSignal = nullptr; CloseHandle(ev);
        expect(!out.m_ok && out.m_cancelled && out.m_lastError == ERROR_CANCELLED);
        expect(out.m_processed == 1);
        expect(g_recorded.size() == 1u && g_recorded[0].msg == WM_CHAR && g_recorded[0].wp == 'A');
    };
};

int main() {}
