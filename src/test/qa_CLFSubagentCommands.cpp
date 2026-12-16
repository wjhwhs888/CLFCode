// qa_CLFSubagentCommands.cpp — S6 /subagent 与 /clear /resume /exit 级联核心
#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFSubagentManager.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFTUI/CLFCommandDispatcher.hpp"
using namespace boost::ut;
using namespace std::chrono_literals;
using namespace CLF::CLFCore;
namespace {
bool waitUntil(const std::function<bool()>& p, int ms=3000){ auto e=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms); while(std::chrono::steady_clock::now()<e){ if(p()) return true; std::this_thread::sleep_for(1ms);} return p(); }
struct WaitChild final : ICLFSubagentChild {
    std::shared_ptr<std::atomic<bool>> started, interrupted, done;
    CLFTurnOutcome run() override { *started=true; while(!interrupted->load()) std::this_thread::sleep_for(1ms); *done=true; CLFTurnOutcome o; o.m_status=CLFTurnOutcome::Status::Interrupted; return o; }
    void requestInterrupt() override { interrupted->store(true); }
    long long totalTokens() const override { return 0; }
};
}
const boost::ut::suite<"CLFSubagentCommands"> tests = [] {
    "S6 命令：/subagent on/off、kill id/all、/clear、/exit cancel+join、/resume 列表不取消"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_subcmd_"};
        CLFAgentConfig cfg; cfg.m_apiKey="k"; cfg.m_modelName="m"; cfg.m_stream=false; cfg.m_contextCompression=false;
        CLFAgentLoop agent(cfg);
        auto started=std::make_shared<std::atomic<bool>>(false), interrupted=std::make_shared<std::atomic<bool>>(false), done=std::make_shared<std::atomic<bool>>(false);
        CLFSubagentManager mgr(cfg,[&](const CLFSubagentSpec&){ auto c=std::make_unique<WaitChild>(); c->started=started; c->interrupted=interrupted; c->done=done; return c; });
        CLF::CLFTUI::CLFCommandDispatcher d(agent, dir.string(), nullptr, nullptr, nullptr);
        d.setSubagentManager(&mgr);
        expect(d.handle("/subagent off")); expect(!mgr.autoWake());
        expect(d.handle("/subagent on")); expect(mgr.autoWake());
        std::string id,err; expect(mgr.launch("waiter","brief","t",id,err));
        expect(waitUntil([&]{ return started->load(); }));
        expect(d.handle("/resume")); expect(mgr.activeCount()==1); // 列表不取消
        expect(d.handle("/subagent kill "+id));
        expect(waitUntil([&]{ return interrupted->load() && done->load(); }));
        expect(mgr.activeCount()==0);
        started->store(false); interrupted->store(false); done->store(false);
        std::string id2; expect(mgr.launch("waiter2","brief","t",id2,err));
        expect(waitUntil([&]{ return started->load(); }));
        expect(d.handle("/clear"));
        expect(waitUntil([&]{ return interrupted->load() && done->load(); }));
        expect(mgr.activeCount()==0);
        started->store(false); interrupted->store(false); done->store(false);
        std::string id3; expect(mgr.launch("waiter3","brief","t",id3,err));
        expect(waitUntil([&]{ return started->load(); }));
        expect(d.handle("/exit"));
        expect(mgr.activeCount()==0);
        expect(d.handle("/subagent kill all"));   // 空表安全
    };
};
int main(){ CLF::CLFCore::CLFLogger::instance().warn("qa_CLFSubagentCommands start"); }
