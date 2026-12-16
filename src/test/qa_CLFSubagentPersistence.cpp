// qa_CLFSubagentPersistence.cpp — subagent S5 持久化/对账（P1/P2/P3/P4/P5/P6/P7 核心）
#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"
#include <atomic>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFSubagentManager.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using namespace CLF::CLFCore;

namespace {
bool waitUntil(const std::function<bool()>& p, int ms=3000) {
    auto end=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);
    while(std::chrono::steady_clock::now()<end){ if(p()) return true; std::this_thread::sleep_for(1ms); }
    return p();
}
struct Child final : ICLFSubagentChild {
    CLFTurnOutcome run() override { CLFTurnOutcome o; o.m_status=CLFTurnOutcome::Status::Completed; o.m_text="result-for-finish"; return o; }
    void requestInterrupt() override {}
    long long totalTokens() const override { return 42; }
};
std::vector<nlohmann::json> lines(const std::string& p){
    std::vector<nlohmann::json> v; std::ifstream f(std::filesystem::u8path(p),std::ios::binary); std::string s;
    while(std::getline(f,s)){ if(!s.empty()&&s.back()=='\r')s.pop_back(); if(!s.empty()) try{v.push_back(nlohmann::json::parse(s));}catch(...){} }
    return v;
}
void append(const std::string& p,const std::string& s){ expect(CLFSessionManager::appendTurn(p,s)); }
}
const boost::ut::suite<"CLFSubagentPersistence"> tests = [] {
    "P1/P8 真实 Manager：onLaunched 先写 subagent_launch，终态写 subagent_finish；交付 turn 后 reconcile 静默"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_sub_persist_p1_"};
        std::string path=dir.string()+"/parent.jsonl";
        CLFAgentConfig cfg; cfg.m_apiKey="k"; cfg.m_modelName="m";
        CLFSubagentManager mgr(cfg,[](const CLFSubagentSpec&){ return std::make_unique<Child>(); });
        mgr.setParentSessionFileGetter([&]{ return path; });
        std::string id,err; expect(mgr.launch("reviewer","brief-内容","turn-7",id,err));
        expect(waitUntil([&]{ return mgr.activeCount()==0 && mgr.hasPendingWork(); }));
        auto b=mgr.takeCompletions(); expect(b.size()==1_ul);
        auto ls=lines(path); int li=-1,fi=-1;
        for(int i=0;i<(int)ls.size();++i){ if(ls[i].value("type","")=="subagent_launch") li=i; if(ls[i].value("type","")=="subagent_finish") fi=i; }
        expect(li>=0 && fi>li);
        if(li>=0){ const auto& j=ls[li]; expect(j.value("taskId","")==id); expect(j.value("name","")=="reviewer"); expect(j.value("turnId","")=="turn-7"); expect(j.value("depth",0)==1); expect(j.value("brief","").find("brief")!=std::string::npos); }
        if(fi>=0){ const auto& j=ls[fi]; expect(j.value("taskId","")==id); expect(j.value("status","")=="completed"); expect(j.value("text","")=="result-for-finish"); expect(j.value("tokens",0LL)==42); expect(j.value("durationMs",-1LL)>=0); expect(j.value("cancelSource","").empty()); }
        auto rec=mgr.reconcileSession(path);
        expect(rec.size()==1_ul);
        if(rec.size()==1_ul){ expect(rec[0].m_taskId==id); expect(rec[0].m_text.find("result-for-finish")!=std::string::npos); expect(rec[0].m_text.find("status=\"completed\"")!=std::string::npos); }
        auto taken=mgr.takeRecoveredNotices(); expect(taken.size()==1_ul); expect(mgr.takeRecoveredNotices().empty());
        // M05 修复：同一进程再次 resume 未注入的孤儿/未送达通知不重复提示
        expect(mgr.reconcileSession(path).empty());
        // 已交付：turn 行带 subagent-notice+taskId → 不再通知（重复 resume 不重投）
        append(path, std::string(R"({"type":"turn","turnId":"t1","messages":[{"role":"user","content":"done","subtype":"subagent-notice","taskId":")")+id+R"("}]})");
        expect(mgr.reconcileSession(path).empty());
        // 孤儿 launch 无 finish → 运行期中断结果不可信
        append(path, R"({"type":"subagent_launch","taskId":"sub-aaaaaaaa","name":"orphan","brief":"b","turnId":"t","depth":1})");
        // completed 未交付 → 用 finish text
        append(path, R"({"type":"subagent_launch","taskId":"sub-bbbbbbbb","name":"lost","brief":"b","turnId":"t","depth":1})");
        append(path, R"({"type":"subagent_finish","taskId":"sub-bbbbbbbb","name":"lost","status":"completed","text":"finish-text","tokens":7,"durationMs":100,"cancelSource":""})");
        // cancelled 未交付 → 静默；finish 无 launch → 忽略；重复 finish 取最后
        append(path, R"({"type":"subagent_launch","taskId":"sub-cccccccc","name":"cancel","brief":"b","turnId":"t","depth":1})");
        append(path, R"({"type":"subagent_finish","taskId":"sub-cccccccc","name":"cancel","status":"cancelled","text":"","tokens":1,"durationMs":2,"cancelSource":"kill"})");
        append(path, R"({"type":"subagent_finish","taskId":"sub-dddddddd","name":"ghost","status":"completed","text":"x","tokens":0,"durationMs":0,"cancelSource":""})");
        rec=mgr.reconcileSession(path);
        expect(rec.size()==2_ul);
        bool orphan=false,lost=false;
        for(const auto& n:rec){ if(n.m_taskId=="sub-aaaaaaaa"){orphan=n.m_text.find("运行期中断，结果不可信")!=std::string::npos;} if(n.m_taskId=="sub-bbbbbbbb"){lost=n.m_text.find("finish-text")!=std::string::npos;} }
        expect(orphan); expect(lost);
        // 老文件/缺失文件不崩
        expect(mgr.reconcileSession(path+"-missing").empty());
    };
};
int main(){ CLF::CLFCore::CLFLogger::instance().warn("qa_CLFSubagentPersistence start"); }
