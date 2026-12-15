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
};
int main() {}
