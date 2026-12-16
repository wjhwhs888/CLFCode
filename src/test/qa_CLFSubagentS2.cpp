// qa_CLFSubagentS2.cpp — subagent S2：CLFSubagentTool + CLFSubagentChild 装配自动化
// 默认全部 fake HTTP，不走网络。REAL-OPTIONAL 用例仅在 CLF_RUN_SUBAGENT_REAL=1 时
// 读取本机 config/agent_settings.local.json 调真实模型做只读派单验收（不打印 Key）。

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFCore/CLFContext.hpp"
#include "CLFCore/CLFFileServiceProxy.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFPluginManager.hpp"
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFSubagentManager.hpp"
#include "CLFNetwork/ICLFHttpClient.hpp"
#include "CLFTools/CLFBuiltinTools.hpp"
#include "CLFTools/CLFSubagentChild.hpp"
#include "CLFTools/CLFSubagentTool.hpp"
#include "CLFTypes/CLFTypes.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFAgentLoop;
using CLF::CLFCore::CLFContext;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFFileServiceProxy;
using CLF::CLFCore::CLFPluginManager;
using CLF::CLFCore::CLFSubagentCompletion;
using CLF::CLFCore::CLFSubagentManager;
using CLF::CLFCore::CLFSubagentSpec;
using CLF::CLFCore::CLFSubagentStatus;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFToolRisk;
using CLF::CLFCore::CLFTurnInput;
using CLF::CLFCore::CLFTurnOutcome;
using CLF::CLFCore::ICLFSubagentChild;
using CLF::CLFTools::CLFSubagentChild;
using CLF::CLFNetwork::CLFHttpResponse;
using CLF::CLFNetwork::ICLFHttpClient;

namespace {

bool waitUntil(const std::function<bool()>& pred, int ms = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

CLFTurnOutcome outcome(CLFTurnOutcome::Status st, std::string text = "", std::string error = "") {
    CLFTurnOutcome o;
    o.m_status = st;
    o.m_text = std::move(text);
    o.m_error = std::move(error);
    o.m_inputCommitted = true;
    return o;
}

bool subIdLike(const std::string& id) {
    if (id.size() != 12 || id.compare(0, 4, "sub-") != 0) return false;
    for (size_t i = 4; i < id.size(); ++i) {
        const char c = id[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

class LambdaChild final : public ICLFSubagentChild {
public:
    std::function<CLFTurnOutcome()> m_run;
    long long m_tokens = 0;
    CLFTurnOutcome run() override { return m_run ? m_run() : outcome(CLFTurnOutcome::Status::Completed, "ok"); }
    void requestInterrupt() override {}
    long long totalTokens() const override { return m_tokens; }
};

class QueueHttp final : public ICLFHttpClient {
public:
    std::deque<CLFHttpResponse> q;
    std::vector<std::string> bodies;
    std::atomic<int> postCalls{0};
    void push(const CLF::CLFNetwork::CLFHttpResponse& r) { q.push_back(r); }
    void pushBody(const std::string& body) {
        CLFHttpResponse r;
        r.m_statusCode = 200;
        r.m_body = body;
        q.push_back(r);
    }
    void setTimeout(int) override {}
    void abort() override {}
    CLFHttpResponse postJson(const std::string&, const std::string& body) override {
        ++postCalls;
        bodies.push_back(body);
        if (q.empty()) throw std::runtime_error("QueueHttp exhausted");
        auto r = q.front(); q.pop_front(); return r;
    }
    CLFHttpResponse postJsonStream(const std::string&, const std::string&,
                                   std::function<void(const std::string&)>) override {
        throw std::runtime_error("QueueHttp: stream not expected");
    }
};

std::string usageJson(int total) {
    if (total <= 0) return "";
    const int prompt = total * 2 / 3;
    const int completion = total - prompt;
    return ",\"usage\":{\"prompt_tokens\":" + std::to_string(prompt) +
           ",\"completion_tokens\":" + std::to_string(completion) +
           ",\"total_tokens\":" + std::to_string(total) + "}";
}

std::string stopBody(const std::string& content, int total = 0) {
    return "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":" +
           nlohmann::json(content).dump() + "},\"finish_reason\":\"stop\"}]" + usageJson(total) + "}";
}

std::string toolCallBody(const std::string& id, const std::string& name,
                         const std::string& argsJson, int total = 0) {
    nlohmann::json fn{{"name", name}, {"arguments", argsJson}};
    nlohmann::json tc{{"id", id}, {"type", "function"}, {"function", fn}};
    nlohmann::json msg{{"role", "assistant"}, {"content", nullptr},
                       {"tool_calls", nlohmann::json::array({tc})}};
    nlohmann::json choice{{"message", msg}, {"finish_reason", "tool_calls"}};
    nlohmann::json body{{"choices", nlohmann::json::array({choice})}};
    if (total > 0) {
        body["usage"] = {{"prompt_tokens", total * 2 / 3},
                         {"completion_tokens", total - total * 2 / 3},
                         {"total_tokens", total}};
    }
    return body.dump();
}

const CLFTool* findTool(const CLFAgentLoop& agent, const std::string& name) {
    for (const auto& t : agent.getTools()) if (t.m_name == name) return &t;
    return nullptr;
}

CLFAgentConfig testCfg() {
    CLFAgentConfig c;
    c.m_apiKey = "test-key";
    c.m_modelName = "test-model";
    c.m_stream = false;
    c.m_contextCompression = false;
    c.m_subagentMaxActive = 2;
    c.m_subagentMaxDepth = 1;
    c.m_subagentResultMaxChars = 4000;
    return c;
}

std::vector<nlohmann::json> readJsonLines(const std::string& path) {
    std::vector<nlohmann::json> out;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        try { out.push_back(nlohmann::json::parse(line)); } catch (...) {}
    }
    return out;
}

CLFSubagentSpec childSpec(const CLFTest::CLFTestTempDir& dir, const std::string& id = "sub-0123abcd") {
    CLFSubagentSpec s;
    s.m_config = testCfg();
    s.m_historyDir = dir.string() + "/subagents/parent-stem";
    s.m_name = "tester";
    s.m_brief = "请读取 README.md 并报告第一行";
    s.m_securityMode = "analyze";
    s.m_visionEnabled = false;
    s.m_allowSubagent = false;
    s.m_depth = 1;
    s.m_taskId = id;
    return s;
}

std::string normalized(const std::string& path) {
    return std::filesystem::u8path(path).lexically_normal().generic_string();
}

} // anonymous namespace

const boost::ut::suite<"CLFSubagentS2"> tests = [] {
    "ST-01 subagent 工具注册：nullptr 不注册；非空恰一个 Read/并发安全/不 concludesTurn/schema/描述；幂等"_test = [] {
        CLFAgentLoop agent(testCfg());
        CLF::CLFTools::registerBuiltinTools(agent, nullptr);
        expect(findTool(agent, "subagent") == nullptr);
        expect(findTool(agent, "echo") != nullptr);
        expect(findTool(agent, "todo_write") != nullptr);
        CLF::CLFTools::registerSubagentTool(agent, nullptr);
        expect(findTool(agent, "subagent") == nullptr);

        size_t before = agent.getTools().size();
        CLFSubagentManager mgr(testCfg(), [](const CLFSubagentSpec&) {
            return std::make_unique<LambdaChild>();
        });
        CLFAgentLoop agent2(testCfg());
        CLF::CLFTools::registerBuiltinTools(agent2, &mgr);
        expect(agent2.getTools().size() == before + 1);
        expect(findTool(agent2, "subagent") != nullptr);
        CLF::CLFTools::registerSubagentTool(agent2, &mgr);   // 幂等
        expect(agent2.getTools().size() == before + 1);
        size_t count = 0;
        for (const auto& t : agent2.getTools()) if (t.m_name == "subagent") ++count;
        expect(count == 1_ul);
        const auto* tool = findTool(agent2, "subagent");
        if (!tool) return;
        expect(tool->m_risk == CLFToolRisk::Read);
        expect(tool->m_isConcurrencySafe && tool->m_isConcurrencySafe("{}"));
        expect(!tool->m_concludesTurn);
        expect(tool->m_description.find("不等待结果") != std::string::npos);
        expect(tool->m_description.find("一次最多同时运行 2 个") != std::string::npos);
        expect(tool->m_description.find("一条命令能出结果") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"description\"") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"prompt\"") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"required\": [\"description\", \"prompt\"]") != std::string::npos);
    };

    "ST-02 handler 参数校验：非法 JSON/缺失/非字符串/空白全部 success:false、零启动"_test = [] {
        CLFAgentLoop agent(testCfg());
        CLFSubagentManager mgr(testCfg(), [](const CLFSubagentSpec&) {
            return std::make_unique<LambdaChild>();
        });
        CLF::CLFTools::registerBuiltinTools(agent, &mgr);
        const auto* tool = findTool(agent, "subagent");
        expect(tool != nullptr);
        if (!tool) return;
        const std::vector<std::string> bad = {
            "", "not-json", "[]", "{}",
            R"({"description":"x"})", R"({"prompt":"x"})",
            R"({"description":1,"prompt":"x"})", R"({"description":"x","prompt":null})",
            R"({"description":"   ","prompt":"x"})", R"({"description":"x","prompt":" \t\n"})",
            R"({"description":"","prompt":"x"})",
        };
        for (const auto& a : bad) {
            const std::string out = tool->m_handler(a);
            nlohmann::json j;
            try { j = nlohmann::json::parse(out); } catch (...) { expect(false); continue; }
            expect(j.value("success", true) == false);
            expect(!j.value("error", "").empty());
        }
        expect(mgr.activeCount() == 0);
        expect(mgr.takeCompletions().empty());
    };

    "ST-03 handler 成功：<50ms 回执（factory睡300ms）、content含taskId、brief追加固定前缀+输出契约、taskId入spec"_test = [] {
        std::mutex mu;
        CLFSubagentSpec seen;
        bool haveSpec = false;
        std::atomic<bool> factoryCalled{false};
        CLFSubagentManager mgr(testCfg(), [&](const CLFSubagentSpec& s) -> std::unique_ptr<ICLFSubagentChild> {
            factoryCalled = true;
            std::this_thread::sleep_for(300ms);
            { std::lock_guard<std::mutex> lk(mu); seen = s; haveSpec = true; }
            auto c = std::make_unique<LambdaChild>();
            c->m_run = [] { return outcome(CLFTurnOutcome::Status::Completed, "child-done"); };
            c->m_tokens = 8;
            return c;
        });
        CLFAgentLoop agent(testCfg());
        CLF::CLFTools::registerBuiltinTools(agent, &mgr);
        const auto* tool = findTool(agent, "subagent");
        expect(tool != nullptr);
        if (!tool) return;
        const auto t0 = std::chrono::steady_clock::now();
        const std::string out = tool->m_handler(
            R"({"description":"reviewer","prompt":"读取 README.md，只报告项目名称。"})");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(ms < 50);
        const auto j = nlohmann::json::parse(out);
        expect(j.value("success", false));
        const std::string id = j.value("taskId", "");
        expect(subIdLike(id));
        const std::string content = j.value("content", "");
        expect(content.find("started subagent reviewer") != std::string::npos);
        expect(content.find("(" + id + ")") != std::string::npos);
        expect(waitUntil([&] { return haveSpec; }));
        expect(mgr.hasPendingWork() || mgr.activeCount() == 0);
        {
            std::lock_guard<std::mutex> lk(mu);
            expect(seen.m_taskId == id);
            expect(seen.m_name == std::string("reviewer"));
            expect(seen.m_brief.rfind("[子代理任务]\n", 0) == 0);
            expect(seen.m_brief.find("读取 README.md，只报告项目名称。") != std::string::npos);
            expect(seen.m_brief.find("完成后用最后一条消息回报（不要复述执行过程）：") != std::string::npos);
            expect(seen.m_brief.find("1. 结论：完成 / 部分完成 / 未完成") != std::string::npos);
            expect(seen.m_brief.find("4. 需要父级知道的意外/风险/待决策点") != std::string::npos);
            expect(seen.m_brief.find("无法与用户交互") != std::string::npos);
            expect(seen.m_brief.find("只改任务书允许改的文件") != std::string::npos);
            expect(!seen.m_config.m_stream);
            expect(!seen.m_config.m_contextCompression);
        }
        expect(waitUntil([&] { return mgr.hasPendingWork() && mgr.activeCount() == 0; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_taskId == id);
            expect(batch[0].m_text == std::string("child-done"));
            expect(batch[0].m_info.m_status == CLFSubagentStatus::Completed);
        }
    };

    "ST-04 handler 拒绝传播：并发满时 success:false error 含上限、不产生第二条；释放后可再派"_test = [] {
        CLFAgentConfig cfg = testCfg();
        cfg.m_subagentMaxActive = 1;
        std::atomic<bool> release{false}, started{false};
        CLFSubagentManager mgr(cfg, [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<LambdaChild>();
            c->m_run = [&] {
                started = true;
                while (!release.load()) std::this_thread::sleep_for(1ms);
                return outcome(CLFTurnOutcome::Status::Completed, "first-done");
            };
            return c;
        });
        CLFAgentLoop agent(cfg);
        CLF::CLFTools::registerBuiltinTools(agent, &mgr);
        const auto* tool = findTool(agent, "subagent");
        expect(tool != nullptr);
        if (!tool) return;
        const std::string a1 = R"({"description":"one","prompt":"task one"})";
        const auto j1 = nlohmann::json::parse(tool->m_handler(a1));
        expect(j1.value("success", false));
        expect(waitUntil([&] { return started.load(); }));
        const auto j2 = nlohmann::json::parse(tool->m_handler(
            R"({"description":"two","prompt":"task two"})"));
        expect(j2.value("success", true) == false);
        expect(j2.value("error", "").find("上限") != std::string::npos);
        expect(mgr.activeCount() == 1);
        release = true;
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_info.m_name == std::string("one"));
        std::string id2, err2;
        expect(mgr.launch("two", "brief", "t", id2, err2));
        expect(waitUntil([&] { return mgr.activeCount() == 0 && mgr.hasPendingWork(); }));
        auto batch2 = mgr.takeCompletions();
        expect(batch2.size() == 1_ul);
        if (batch2.size() == 1_ul) expect(batch2[0].m_info.m_name == std::string("two"));
    };

    "ST-05 父上下文只收回执：模型 tool_call subagent → role=tool receipt；无子结果/无 subagent-notice 提前注入"_test = [] {
        auto http = std::make_shared<QueueHttp>();
        http->pushBody(toolCallBody("call_sub_1", "subagent",
            R"({"description":"reader","prompt":"read only task"})"));
        http->pushBody(stopBody("parent finished", 30));
        CLFAgentLoop parent(testCfg(), http);
        std::atomic<bool> childFinished{false};
        CLFSubagentManager mgr(testCfg(), [&](const CLFSubagentSpec&) {
            auto c = std::make_unique<LambdaChild>();
            c->m_run = [&] {
                childFinished = true;
                return outcome(CLFTurnOutcome::Status::Completed, "CHILD_SECRET_ANSWER_0123456789");
            };
            return c;
        });
        CLF::CLFTools::registerBuiltinTools(parent, &mgr);
        expect(findTool(parent, "subagent") != nullptr);
        CLFTurnInput in;
        in.m_text = "派一个只读子任务";
        const auto out = parent.runTurnEx(in);
        expect(out.m_status == CLFTurnOutcome::Status::Completed);
        expect(out.m_text == std::string("parent finished"));
        expect(http->postCalls.load() == 2);
        expect(waitUntil([&] { return childFinished.load(); }));
        mgr.waitForIdle();
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_text == std::string("CHILD_SECRET_ANSWER_0123456789"));

        bool hasReceipt = false, hasSecret = false, hasNotice = false;
        std::string receipt;
        for (const auto& m : parent.getContext().getMessages()) {
            if (m.m_role == "tool" && m.m_content.find("started subagent reader") != std::string::npos) {
                hasReceipt = true;
                receipt = m.m_content;
            }
            if (m.m_content.find("CHILD_SECRET_ANSWER_0123456789") != std::string::npos) hasSecret = true;
            if (m.m_subtype == "subagent-notice") hasNotice = true;
        }
        expect(hasReceipt);
        expect(receipt.find("(\"sub-") != std::string::npos || receipt.find("(sub-") != std::string::npos);
        expect(!hasSecret);
        expect(!hasNotice);
    };

    "SC-01 真 child：独立 loop/bus/writer/session 子目录；run 单回合返回最终文本；tokens 缓存；事件日志+turn 完整；无 subagent 工具（depth裁剪）"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_subagent_child_sc01_"};
        CLFSubagentSpec spec = childSpec(dir, "sub-0a1b2c3d");
        spec.m_brief = "请调用 echo 后给出最终回答。";
        auto http = std::make_shared<QueueHttp>();
        http->pushBody(toolCallBody("call_echo_1", "echo", R"({"message":"sub-hello"})", 0));
        http->pushBody(stopBody("child final after echo", 150));
        CLFTurnOutcome out;
        std::string sessionFile;
        long long tokens = -1;
        std::vector<std::string> toolNames;
        std::string modeName;
        bool vision = true;
        {
            CLFSubagentChild child(spec, nullptr, nullptr, nullptr, http);
            sessionFile = child.childSessionFile();
            tokens = child.totalTokens();
            expect(tokens == 0);   // 运行前不读 child
            auto* loop = child.loopForTest();
            expect(loop != nullptr);
            if (loop) {
                modeName = loop->getSecurityModeName();
                vision = loop->isImageInputEnabled();
                for (const auto& t : loop->getTools()) toolNames.push_back(t.m_name);
            }
            out = child.run();
            tokens = child.totalTokens();
        }
        expect(out.m_status == CLFTurnOutcome::Status::Completed);
        expect(out.m_text == std::string("child final after echo"));
        expect(tokens == 150);
        expect(modeName == std::string("analyze"));
        expect(!vision);
        expect(std::find(toolNames.begin(), toolNames.end(), "subagent") == toolNames.end());
        expect(std::find(toolNames.begin(), toolNames.end(), "echo") != toolNames.end());
        expect(std::find(toolNames.begin(), toolNames.end(), "todo_write") != toolNames.end());
        expect(http->postCalls.load() == 2);

        const std::string np = normalized(sessionFile);
        expect(np.find("/subagents/parent-stem/sub-0a1b2c3d/") != std::string::npos);
        expect(np.find("subagent-tester") != std::string::npos);
        expect(std::filesystem::exists(std::filesystem::u8path(sessionFile)));
        const auto lines = readJsonLines(sessionFile);
        int headers = 0, turns = 0, eventLogs = 0, echoEvents = 0, summaries = 0;
        bool userBriefSeen = false, finalSeen = false;
        for (const auto& j : lines) {
            const std::string type = j.value("type", "");
            if (type == "header") {
                ++headers;
                expect(j.value("model", "") == std::string("test-model"));
            } else if (type == "turn") {
                ++turns;
                if (j.contains("messages") && j["messages"].is_array()) {
                    for (const auto& m : j["messages"]) {
                        const std::string role = m.value("role", "");
                        const std::string content = m.value("content", "");
                        if (role == "user" && content == spec.m_brief) {
                            userBriefSeen = true;
                        }
                        if (role == "assistant" && content == std::string("child final after echo")) finalSeen = true;
                    }
                }
            } else if (type == "event_log") {
                ++eventLogs;
                if (j.value("name", "") == std::string("echo")) ++echoEvents;
            } else if (type == "summary") {
                ++summaries;
            }
        }
        expect(headers == 1);
        expect(turns >= 1);
        expect(eventLogs >= 1);
        expect(echoEvents >= 1);
        expect(userBriefSeen);
        expect(finalSeen);
        expect(summaries == 0);
    };

    "SC-02 confirm 一律拒绝：edit 模式下自定义 Write 工具 handler 不被调用；模型收到拒绝后仍能完成"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_subagent_child_sc02_"};
        CLFSubagentSpec spec = childSpec(dir, "sub-1234abcd");
        spec.m_securityMode = "edit";
        spec.m_brief = "尝试写操作";
        auto http = std::make_shared<QueueHttp>();
        http->pushBody(toolCallBody("call_write_1", "dummy_write", "{}"));
        http->pushBody(stopBody("write denied handled"));
        std::atomic<int> writeCalls{0};
        CLFTurnOutcome out;
        {
            CLFSubagentChild child(spec, nullptr, nullptr, nullptr, http);
            expect(child.loopForTest()!=nullptr && std::string(child.loopForTest()->getSecurityModeName())=="edit");
            CLFTool tool;
            tool.m_name = "dummy_write";
            tool.m_description = "test write tool";
            tool.m_parametersSchema = R"({"type":"object","properties":{}})";
            tool.m_risk = CLFToolRisk::Write;
            tool.m_handler = [&](const std::string&) { ++writeCalls; return std::string(R"({"success":true,"content":"written"})"); };
            child.loopForTest()->registerTool(std::move(tool));
            out = child.run();
        }
        expect(out.m_status == CLFTurnOutcome::Status::Completed);
        expect(out.m_text == std::string("write denied handled"));
        expect(writeCalls.load() == 0);
        expect(http->postCalls.load() == 2);
    };

    "SC-03 sticky 预取消：requestInterrupt 转发子 loop；run 返回 Interrupted、零 HTTP、tokens 0"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_subagent_child_sc03_"};
        auto http = std::make_shared<QueueHttp>();
        CLFTurnOutcome out;
        {
            CLFSubagentChild child(childSpec(dir, "sub-abcdef12"), nullptr, nullptr, nullptr, http);
            child.requestInterrupt();
            out = child.run();
            expect(child.totalTokens() == 0);
        }
        expect(out.m_status == CLFTurnOutcome::Status::Interrupted);
        expect(http->postCalls.load() == 0);
    };

    "SC-04 vision 继承：spec.m_visionEnabled=true → loop 图片输入开启；false → 关闭"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_subagent_child_sc04_"};
        CLFSubagentSpec spec = childSpec(dir, "sub-vision1");
        spec.m_visionEnabled = true;
        {
            CLFSubagentChild child(spec, nullptr, nullptr, nullptr, std::make_shared<QueueHttp>());
            expect(child.loopForTest() != nullptr && child.loopForTest()->isImageInputEnabled());
        }
        spec.m_taskId = "sub-vision0";
        spec.m_visionEnabled = false;
        {
            CLFSubagentChild child(spec, nullptr, nullptr, nullptr, std::make_shared<QueueHttp>());
            expect(child.loopForTest() != nullptr && !child.loopForTest()->isImageInputEnabled());
        }
    };

    "SC-05 allowSubagent=true 时才注册 subagent 工具（depth裁剪）；makeSubagentChild 工厂返回真 child"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_subagent_child_sc05_"};
        CLFSubagentSpec spec = childSpec(dir, "sub-allow01");
        spec.m_allowSubagent = true;
        CLFSubagentManager dummy(testCfg(), [](const CLFSubagentSpec&) { return std::make_unique<LambdaChild>(); });
        CLFPluginManager noPlugins;
        {
            CLFSubagentChild child(spec, &dummy, &noPlugins, nullptr, std::make_shared<QueueHttp>());
            expect(child.loopForTest()!=nullptr && findTool(*child.loopForTest(), "subagent") != nullptr);
        }
        spec.m_allowSubagent = false;
        spec.m_taskId = "sub-nested0";
        {
            CLFSubagentChild child(spec, &dummy, &noPlugins, nullptr, std::make_shared<QueueHttp>());
            expect(child.loopForTest()!=nullptr && findTool(*child.loopForTest(), "subagent") == nullptr);
        }
        spec.m_taskId = "sub-factory1";
        auto made = CLF::CLFTools::makeSubagentChild(spec, dummy, noPlugins, nullptr);
        expect(made != nullptr);
        expect(made && std::unique_ptr<CLF::CLFCore::ICLFSubagentChild>(std::move(made)) != nullptr);
    };

    "REAL-OPTIONAL：CLF_RUN_SUBAGENT_REAL=1 用 local 配置真实模型只读派单（默认跳过）"_test = [] {
        if (std::getenv("CLF_RUN_SUBAGENT_REAL") == nullptr ||
            std::string(std::getenv("CLF_RUN_SUBAGENT_REAL")) != "1") {
            return;   // 默认 ctest 不触网
        }
        const std::string root = CLF::CLFCore::CLFConfigLoader::findProjectRoot();
        CLFAgentConfig cfg;
        const std::string localCfg = root + "/config/agent_settings.local.json";
        const bool loaded = CLF::CLFCore::CLFConfigLoader::loadFromFileWithEnv(localCfg, cfg);
        expect(loaded);
        expect(!cfg.m_apiKey.empty());
        cfg.m_stream = false;
        cfg.m_contextCompression = false;
        cfg.m_subagentMaxActive = 2;
        cfg.m_subagentMaxDepth = 1;
        cfg.m_subagentResultMaxChars = 4000;

        CLFPluginManager pluginManager;
        const int pluginCount = pluginManager.loadAll();
        expect(pluginCount > 0);
        CLFFileServiceProxy fileProxy(&pluginManager);
        CLFTest::CLFTestTempDir dir{"clf_subagent_real_"};

        CLFAgentLoop parent(cfg, nullptr, {}, &fileProxy);
        parent.setHistoryDir(dir.string());
        parent.setSecurityMode(CLF::CLFCore::CLFSecurityMode::Analyze);
        CLFSubagentManager* mgrPtr = nullptr;
        CLFSubagentManager mgr(cfg, [&](const CLFSubagentSpec& spec) -> std::unique_ptr<ICLFSubagentChild> {
            return CLF::CLFTools::makeSubagentChild(spec, *mgrPtr, pluginManager, &fileProxy);
        });
        mgrPtr = &mgr;
        mgr.setParentSessionFileGetter([&] { return parent.getActiveSessionFile(); });
        mgr.setParentSecurityModeGetter([&] { return std::string(parent.getSecurityModeName()); });
        mgr.setParentVisionEnabledGetter([&] { return parent.isImageInputEnabled(); });
        mgr.setAutoWake(cfg.m_subagentAutoWake);
        CLF::CLFTools::registerBuiltinTools(parent, &mgr);
        CLF::CLFTools::registerPluginTools(parent, pluginManager);
        expect(findTool(parent, "subagent") != nullptr);
        expect(findTool(parent, "read_file") != nullptr);
        expect(findTool(parent, "execute_command") != nullptr);
        parent.beginTurnSession("subagent-live-parent");

        CLFTurnInput in;
        in.m_text =
            "请立即调用 subagent 工具派发一个只读子任务，不要自己读取文件。"
            "工具参数 description 填 readme-review；prompt 填：请读取当前工作区 README.md 的前 5 行，"
            "并用一句话报告其中提到的项目名称。只读，不要修改任何文件。"
            "派发后请立即结束本轮，只简短说明已派发即可，不要等待子任务完成，不要自己读取 README。";
        const auto parentOut = parent.runTurnEx(in);
        std::cout << "[REAL] model=" << cfg.m_modelName << " plugins=" << pluginCount
                  << " parentStatus=" << static_cast<int>(parentOut.m_status) << std::endl;
        expect(parentOut.m_status == CLFTurnOutcome::Status::Completed);

        std::string receipt;
        for (const auto& m : parent.getContext().getMessages()) {
            if (m.m_role == "tool" && m.m_content.find("started subagent readme-review") != std::string::npos) {
                receipt = m.m_content;
            }
        }
        expect(!receipt.empty());
        const auto posOpen = receipt.find("(sub-");
        expect(posOpen != std::string::npos);
        std::string taskId;
        if (posOpen != std::string::npos) taskId = receipt.substr(posOpen + 1, 12);
        expect(subIdLike(taskId));

        mgr.waitForIdle();
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.empty()) return;
        const auto& c = batch[0];
        std::cout << "[REAL] child taskId=" << c.m_info.m_taskId << " status=" << static_cast<int>(c.m_info.m_status)
                  << " tokens=" << c.m_info.m_tokens << " durationMs=" << c.m_durationMs
                  << " textChars=" << c.m_text.size() << std::endl;
        if (!c.m_diagnostic.empty()) std::cout << "[REAL] child diagnostic=" << c.m_diagnostic.substr(0, 300) << std::endl;
        expect(c.m_info.m_taskId == taskId);
        expect(c.m_info.m_status == CLFSubagentStatus::Completed);
        expect(c.m_info.m_tokens > 0);
        expect(!c.m_text.empty());
        expect(c.m_text.find("CLFCode") != std::string::npos);

        bool parentHasChildText = false, parentHasNotice = false;
        for (const auto& m : parent.getContext().getMessages()) {
            if (!c.m_text.empty() && m.m_content.find(c.m_text) != std::string::npos) parentHasChildText = true;
            if (m.m_subtype == "subagent-notice") parentHasNotice = true;
        }
        expect(!parentHasChildText);
        expect(!parentHasNotice);

        const std::string parentFile = parent.getActiveSessionFile();
        expect(!parentFile.empty());
        const std::filesystem::path pp = std::filesystem::u8path(parentFile);
        const std::filesystem::path taskDir = pp.parent_path() / "subagents" / pp.stem() / std::filesystem::u8path(taskId);
        std::filesystem::path childFile;
        std::error_code ec;
        if (std::filesystem::exists(taskDir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(taskDir, ec)) {
                if (entry.is_regular_file() && entry.path().extension() == ".jsonl") { childFile = entry.path(); break; }
            }
        }
        expect(!childFile.empty());
        int headers = 0, turns = 0, events = 0, readFileEvents = 0, notices = 0, summaries = 0;
        auto scanChildFile = [&]() {
            headers = turns = events = readFileEvents = notices = summaries = 0;
            if (childFile.empty() || !std::filesystem::exists(childFile, ec)) return false;
            for (const auto& j : readJsonLines(childFile.string())) {
                const std::string type = j.value("type", "");
                if (type == "header") ++headers;
                else if (type == "turn") ++turns;
                else if (type == "event_log") { ++events; if (j.value("name", "") == "read_file") ++readFileEvents; }
                else if (type == "summary") ++summaries;
                if (j.value("subtype", "") == "subagent-notice") ++notices;
            }
            return headers == 1 && turns >= 1 && events >= 1;
        };
        if (!childFile.empty()) {
            // child 由 manager Task 保活到下一次 reap；writer 后台线程 drain 是异步的。
            (void)waitUntil(scanChildFile, 3000);
            std::cout << "[REAL] childSession=" << childFile.filename().string()
                      << " headers=" << headers << " turns=" << turns << " eventLogs=" << events
                      << " readFileEvents=" << readFileEvents << std::endl;
        }
        expect(headers == 1);
        expect(turns >= 1);
        expect(events >= 1);
        expect(summaries == 0);
        expect(notices == 0);
        expect(readFileEvents >= 1);
        std::cout << "[REAL] PASS: parent receipt only; child read-only session complete; tokens="
                  << c.m_info.m_tokens << " result=" << c.m_text.substr(0, 160) << std::endl;
    };
};

int main() {
    CLF::CLFCore::CLFLogger::instance().warn("qa_CLFSubagentS2 start");
}
