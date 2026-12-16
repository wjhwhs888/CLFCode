// qa_CLFConsentRouting.cpp — ToolExecutor→CLFConsentManager 路由/授权集成测试
#include <boost/ut.hpp>

#include "CLFCore/CLFConsentManager.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFToolExecutor.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <string>
#include <vector>

using namespace boost::ut;
using namespace CLF::CLFCore;

namespace {

struct Probe {
    int calls = 0;
    CLFInteractionPrompt last;
    CLFInteractionChoice choice = CLFInteractionChoice::AllowOnce;
    CLFInteractionResult operator()(const CLFInteractionPrompt& p) {
        ++calls;
        last = p;
        return {choice, "", {}};
    }
};

CLFTool commandTool(const std::string& name = "execute_command") {
    CLFTool t;
    t.m_name = name;
    t.m_risk = CLFToolRisk::Command;
    t.m_handler = [](const std::string&) { return std::string(R"({"success":true,"content":"ran"})"); };
    return t;
}

CLFToolResult runOne(CLFToolExecutor& executor, const std::string& name, const std::string& cmd) {
    CLFToolCall call;
    call.m_id = "call-1";
    call.m_name = name;
    call.m_arguments = nlohmann::json{{"command", cmd}}.dump();
    auto results = executor.execute({call});
    return results.empty() ? CLFToolResult{} : results[0];
}

} // namespace

const boost::ut::suite<"CLFConsentRouting"> tests = [] {
    "B-03/04 Edit normal command only AllowOnce, AllowSession forged not stored"_test = [] {
        Probe probe;
        probe.choice = CLFInteractionChoice::AllowSession; // 即使 UI伪造返回 session，不可授权类型不得记
        CLFConsentManager consent;
        consent.setUiPrompter(std::ref(probe));
        std::vector<CLFTool> tools{commandTool()};
        CLFSecurityPolicy policy(CLFSecurityMode::Edit);
        ToolStats stats;
        CLFToolExecutor executor(tools, policy, nullptr, stats, nullptr, nullptr, nullptr,
                                 nullptr, nullptr, nullptr, nullptr, {}, nullptr, {}, &consent);
        const auto r = runOne(executor, "execute_command", "echo hi");
        expect(r.m_content.find("ran") != std::string::npos);
        expect(probe.calls == 1);
        expect(probe.last.m_actionType == "command.execute");
        expect(!probe.last.m_allowSession);
        expect(!consent.isGranted("command.execute"));
        expect(!consent.isGranted("command.execute", ""));
        const auto r2 = runOne(executor, "execute_command", "echo again");
        expect(r2.m_content.find("ran") != std::string::npos);
        expect(probe.calls == 2); // 没有意外会话授权
    };
    "B-05 dangerous command AllowSession covers later dangerous same type no prompt"_test = [] {
        Probe probe;
        probe.choice = CLFInteractionChoice::AllowSession;
        CLFConsentManager consent;
        consent.setUiPrompter(std::ref(probe));
        std::vector<CLFTool> tools{commandTool()};
        CLFSecurityPolicy policy(CLFSecurityMode::Auto);
        policy.setCommandAllowlist({});
        ToolStats stats;
        CLFToolExecutor executor(tools, policy, nullptr, stats, nullptr, nullptr, nullptr,
                                 nullptr, nullptr, nullptr, nullptr, {}, nullptr, {}, &consent);
        const std::string danger = "rm -rf /";
        expect(policy.isDangerousCommand(danger));
        const auto r = runOne(executor, "execute_command", danger);
        expect(r.m_content.find("ran") != std::string::npos);
        expect(probe.calls == 1);
        expect(probe.last.m_actionType == "command.dangerous");
        expect(probe.last.m_allowSession);
        expect(consent.isGranted("command.dangerous"));
        const auto r2 = runOne(executor, "execute_command", danger);
        expect(r2.m_content.find("ran") != std::string::npos);
        expect(probe.calls == 1); // 同会话同类型免确认
        // 另一危险命令仍同型命中（类型级）
        const auto r3 = runOne(executor, "execute_command", "del /f /s /q C:\\*");
        expect(r3.m_content.find("ran") != std::string::npos);
        expect(probe.calls == 1);
        consent.clearAll("reset");
        expect(!consent.isGranted("command.dangerous"));
        (void)runOne(executor, "execute_command", danger);
        expect(probe.calls == 2);
    };
    "B-01 Deny blocks command; AllowOnce runs only once without grant"_test = [] {
        Probe probe;
        probe.choice = CLFInteractionChoice::Deny;
        CLFConsentManager consent;
        consent.setUiPrompter(std::ref(probe));
        std::vector<CLFTool> tools{commandTool()};
        CLFSecurityPolicy policy(CLFSecurityMode::Edit);
        ToolStats stats;
        CLFToolExecutor executor(tools, policy, nullptr, stats, nullptr, nullptr, nullptr,
                                 nullptr, nullptr, nullptr, nullptr, {}, nullptr, {}, &consent);
        const auto denied = runOne(executor, "execute_command", "echo no");
        expect(denied.m_content.find("ran") == std::string::npos);
        expect(denied.m_content.find("Denied") != std::string::npos);
        expect(probe.calls == 1 && !consent.isGranted("command.execute"));
        probe.choice = CLFInteractionChoice::AllowOnce;
        const auto ok = runOne(executor, "execute_command", "echo yes");
        expect(ok.m_content.find("ran") != std::string::npos);
        expect(probe.calls == 2 && !consent.isGranted("command.execute"));
    };
};

int main() {}
