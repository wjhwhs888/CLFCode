// qa_CLFConsentManager.cpp — 统一确认/会话内授权 A 组纯模块测试
#include <boost/ut.hpp>

#include "CLFCore/CLFConsentManager.hpp"

#include <atomic>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace boost::ut;
using namespace CLF::CLFCore;

namespace {

struct FakeUi {
    int calls = 0;
    CLFInteractionPrompt last;
    CLFInteractionChoice answer = CLFInteractionChoice::AllowOnce;
    CLFInteractionResult operator()(const CLFInteractionPrompt& prompt) {
        ++calls;
        last = prompt;
        return {answer, "", {}};
    }
};

std::set<std::string> grantableIds() {
    std::set<std::string> out;
    for (const auto& t : defaultCLFActionTypes()) if (t.m_allowSession) out.insert(t.m_id);
    return out;
}

} // namespace

const boost::ut::suite<"CLFConsentManager"> tests = [] {
    "A-01 registry exact 7 grantable and scope kinds"_test = [] {
        const std::set<std::string> expected{
            "cua.screenshot", "cua.click", "cua.scroll", "cua.type_text", "cua.press_key",
            "command.dangerous", "web_fetch.post"};
        expect(grantableIds() == expected);
        for (const auto& t : defaultCLFActionTypes()) {
            if (t.m_id.rfind("cua.", 0) == 0) expect(t.m_allowSession && t.m_windowScoped);
            if (t.m_id == "command.dangerous" || t.m_id == "web_fetch.post")
                expect(t.m_allowSession && !t.m_windowScoped);
            if (t.m_id == "file.write" || t.m_id == "file.edit" ||
                t.m_id == "command.execute" || t.m_id == "command.background")
                expect(!t.m_allowSession);
        }
    };
    "A-02..05 allow once/session and scope/type isolation"_test = [] {
        CLFConsentManager m;
        FakeUi ui;
        m.setUiPrompter(std::ref(ui));
        const CLFConsentRequest cuaA{"cua.screenshot", "token-A", "截图确认"};
        expect(m.requestPermission(cuaA) == CLFInteractionChoice::AllowOnce);
        expect(ui.calls == 1);
        expect(ui.last.m_allowSession);
        expect(ui.last.m_actionType == "cua.screenshot");
        expect(!m.isGranted("cua.screenshot", "token-A"));
        expect(m.requestPermission(cuaA) == CLFInteractionChoice::AllowOnce);
        expect(ui.calls == 2);

        ui.answer = CLFInteractionChoice::AllowSession;
        expect(m.requestPermission(cuaA) == CLFInteractionChoice::AllowSession);
        expect(ui.calls == 3);
        expect(m.isGranted("cua.screenshot", "token-A"));
        expect(!m.isGranted("cua.screenshot", "token-B"));
        expect(m.requestPermission(cuaA) == CLFInteractionChoice::AllowOnce);
        expect(ui.calls == 3); // 授权命中不弹 UI
        ui.answer = CLFInteractionChoice::AllowOnce;
        m.requestPermission({"cua.screenshot", "token-B", "x"});
        expect(ui.calls == 4);
        m.requestPermission({"cua.click", "token-A", "x"});
        expect(ui.calls == 5);
        expect(m.isGranted("cua.screenshot", "token-A"));
        expect(!m.isGranted("cua.click", "token-A"));
    };
    "A-06 session scoped dangerous/post only grantable types"_test = [] {
        CLFConsentManager m;
        FakeUi ui;
        ui.answer = CLFInteractionChoice::AllowSession;
        m.setUiPrompter(std::ref(ui));
        expect(m.requestPermission({"command.dangerous", "", "danger"}) ==
               CLFInteractionChoice::AllowSession);
        expect(m.isGranted("command.dangerous"));
        expect(m.requestPermission({"command.dangerous", "", "danger2"}) ==
               CLFInteractionChoice::AllowOnce);
        expect(ui.calls == 1);
        m.requestPermission({"command.execute", "", "normal"});
        expect(ui.last.m_allowSession == false);
        expect(!m.isGranted("command.execute"));
        m.requestPermission({"web_fetch.post", "", "post"});
        expect(m.isGranted("web_fetch.post"));
        m.requestPermission({"file.write", "", "write"});
        expect(!ui.last.m_allowSession);
        expect(!m.isGranted("file.write"));
        expect(!m.isGrantable("never.seen"));
    };
    "A-07..09 deny/cancel/timeout/invalid scope/forged no grant"_test = [] {
        CLFConsentManager m;
        FakeUi ui;
        m.setUiPrompter(std::ref(ui));
        for (auto choice : {CLFInteractionChoice::Deny, CLFInteractionChoice::Cancel,
                            CLFInteractionChoice::Timeout}) {
            ui.answer = choice;
            expect(m.requestPermission({"command.dangerous", "", "danger"}) == choice);
            expect(!m.isGranted("command.dangerous"));
        }
        ui.calls = 0;
        ui.answer = CLFInteractionChoice::AllowSession;
        // CUA 缺 window token：不可会话授权，即使伪造返回 AllowSession 也不得写入
        expect(m.requestPermission({"cua.screenshot", "", "missing token"}) ==
               CLFInteractionChoice::AllowOnce);
        expect(ui.calls == 1 && !ui.last.m_allowSession);
        expect(!m.isGranted("cua.screenshot"));
        // Session 类型传入非空 scope 同样不可授权
        expect(m.requestPermission({"web_fetch.post", "bogus-scope", "x"}) ==
               CLFInteractionChoice::AllowOnce);
        expect(!m.isGranted("web_fetch.post", "bogus-scope") && !m.isGranted("web_fetch.post"));
        // 未知 actionType 不可授权
        expect(m.requestPermission({"future.unknown", "", "x"}) == CLFInteractionChoice::AllowOnce);
        expect(!ui.last.m_allowSession && !m.isGranted("future.unknown"));
    };
    "A-10..13 clear/generation/list/no persistence/thread safety"_test = [] {
        CLFConsentManager m;
        const std::string secretToken = "RAW-SECRET-TOKEN-123456789";
        FakeUi ui;
        ui.answer = CLFInteractionChoice::AllowSession;
        m.setUiPrompter(std::ref(ui));
        m.requestPermission({"cua.screenshot", secretToken, "x"});
        m.requestPermission({"command.dangerous", "", "x"});
        expect(m.isGranted("cua.screenshot", secretToken));
        expect(m.isGranted("command.dangerous"));
        const auto listed = m.listGrants();
        expect(listed.size() == 2u);
        bool leak = false;
        for (const auto& g : listed) {
            if (g.m_scopeDigest.find(secretToken) != std::string::npos) leak = true;
            if (!g.m_scopeDigest.empty() && g.m_scopeDigest.rfind("窗#", 0) != 0) leak = true;
        }
        expect(!leak);
        const auto g0 = m.generation();
        m.clearAll("test");
        expect(m.generation() == g0 + 1);
        expect(!m.isGranted("cua.screenshot", secretToken));
        expect(!m.isGranted("command.dangerous"));
        expect(m.listGrants().empty());
        ui.calls = 0;
        m.requestPermission({"cua.screenshot", secretToken, "x"});
        expect(ui.calls == 1);

        // generation: UI 等待期间 clearAll，旧 AllowSession 不得复活写入
        CLFConsentManager m2;
        std::function<CLFInteractionResult(const CLFInteractionPrompt&)> racing;
        racing = [&m2](const CLFInteractionPrompt&) {
            m2.clearAll("during wait");
            return CLFInteractionResult{CLFInteractionChoice::AllowSession, "", {}};
        };
        m2.setUiPrompter(racing);
        expect(m2.requestPermission({"web_fetch.post", "", "x"}) ==
               CLFInteractionChoice::AllowOnce);
        expect(!m2.isGranted("web_fetch.post"));
        // 新实例空，不持久化
        CLFConsentManager fresh;
        expect(!fresh.isGranted("command.dangerous"));
        expect(!fresh.hasUiPrompter());
        expect(fresh.requestPermission({"command.dangerous", "", "x"}) ==
               CLFInteractionChoice::Deny);

        CLFConsentManager mt;
        FakeUi mtui;
        mtui.answer = CLFInteractionChoice::AllowSession;
        mt.setUiPrompter(std::ref(mtui));
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            while (!stop.load()) (void)mt.isGranted("command.dangerous");
        });
        for (int i = 0; i < 20; ++i) {
            mt.requestPermission({"command.dangerous", "", "x"});
            mt.clearAll();
        }
        stop.store(true);
        reader.join();
        expect(true);
    };
};

int main() {}
