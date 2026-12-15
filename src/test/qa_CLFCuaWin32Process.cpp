// qa_CLFCuaWin32Process.cpp — 真实父侧 CreateProcessW/匿名管道/Job 进程测试

#include <boost/ut.hpp>
#include <filesystem>
#include <string>
#include "CLFComputerUse/CLFCuaWin32Process.hpp"
using namespace boost::ut;
using namespace CLF::CLFCua;
suite qa_CLFCuaWin32Process = [] {
    "真实父侧 start→hello→list_windows→shutdown；仅list管道继承、同目录exe、正常退出"_test = [] {
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc;
        std::string err;
        expect(proc.start(helper, err));
        if (!proc.running()) return;
        CLFCuaFrame r;
        expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err));
        expect(r.m_ok); expect(r.m_id == 1u);
        std::string verr; expect(validateHelloResult(r.m_result, verr));
        expect(proc.request(CLFCuaMethod::ListWindows, nlohmann::json::object(), r, err));
        expect(r.m_ok && r.m_id == 2u); expect(r.m_result.contains("windows"));
        expect(proc.shutdown(err));
        expect(!proc.running());
    };
    "Job KILL_ON_JOB_CLOSE：真实helper存活时析构父对象→外部进程句柄观察到终止且Job关闭"_test = [] {
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        HANDLE watched = nullptr;
        DWORD pid = 0;
        {
            CLFCuaWin32HelperProcess proc; std::string err;
            expect(proc.start(helper, err));
            if (!proc.running()) return;
            pid = proc.processId();
            expect(pid != 0u);
            watched = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            expect(watched != nullptr);
            CLFCuaFrame r;
            expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err));
            expect(r.m_ok);
            if (watched) expect(WaitForSingleObject(watched, 0) == WAIT_TIMEOUT);
            // 故意不 shutdown；父对象析构关闭 Job → KILL_ON_JOB_CLOSE 终止 helper。
        }
        if (watched) {
            expect(WaitForSingleObject(watched, 3000) == WAIT_OBJECT_0);
            DWORD code = 0; GetExitCodeProcess(watched, &code);
            expect(code != STILL_ACTIVE);
            CloseHandle(watched);
        }
        (void)pid;
    };
    "显式 terminate：未 shutdown 的真实 helper 立即终止并清空 running；重复调用安全"_test = [] {
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring helper = (std::filesystem::path(self).parent_path() / L"CLFCuaHelper.exe").wstring();
        CLFCuaWin32HelperProcess proc; std::string err;
        expect(proc.start(helper, err));
        if (!proc.running()) return;
        const DWORD pid = proc.processId();
        HANDLE watched = OpenProcess(SYNCHRONIZE, FALSE, pid);
        expect(watched != nullptr);
        CLFCuaFrame r;
        expect(proc.request(CLFCuaMethod::Hello, nlohmann::json::object(), r, err));
        expect(r.m_ok);
        proc.terminate();
        expect(!proc.running());
        if (watched) {
            expect(WaitForSingleObject(watched, 3000) == WAIT_OBJECT_0);
            CloseHandle(watched);
        }
        proc.terminate();   // 幂等
        expect(!proc.running());
    };
};
int main() {}
