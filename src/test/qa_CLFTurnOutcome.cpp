// qa_CLFTurnOutcome.cpp — subagent S0 回合终态与结构化结果测试（E1-E9 + Repl 打印规则）
// 设计依据：.dsh/plans/design/设计-subagent机制与实现.md v3 §三 3.1、§七 S0
// 仅用 Mock HTTP / 本地事件总线，不走真实网络、不起 writer 后台线程。

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <atomic>
#include <deque>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFSessionWriter.hpp"
#include "CLFNetwork/ICLFHttpClient.hpp"
#include "CLFTUI/CLFRepl.hpp"
#include "CLFTypes/CLFEventBus.hpp"
#include "CLFTypes/CLFEvents.hpp"
#include "CLFTypes/ICLFOutput.hpp"

using namespace boost::ut;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFAgentLoop;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFSessionWriter;
using CLF::CLFCore::CLFSubagentNotice;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFTurnInput;
using CLF::CLFCore::CLFTurnOutcome;
using CLF::CLFNetwork::CLFHttpResponse;
using CLF::CLFNetwork::ICLFHttpClient;
using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventBus;
using CLF::CLFTypes::CLFEventType;
using CLF::CLFTypes::ChannelPolicy;
using CLF::CLFTypes::ICLFOutput;

namespace {

// 顺序消费的 Mock HTTP：同步/流式各自队列；支持流式行后钩子与同步在途钩子。
class TurnMockHttp final : public ICLFHttpClient {
public:
    std::deque<CLFHttpResponse> m_syncReplies;
    std::deque<std::vector<std::string>> m_streamReplies;
    std::vector<std::string> m_lastBodies;
    int m_syncCalls = 0;
    int m_streamCalls = 0;
    int m_abortCalls = 0;
    int m_hookAfterLine = -1;
    std::function<void()> m_onLineHook;
    std::function<void()> m_onSyncCall;

    void pushSync(const std::string& body, const std::string& error = "") {
        CLFHttpResponse r;
        r.m_statusCode = 200;
        r.m_body = body;
        r.m_error = error;
        m_syncReplies.push_back(std::move(r));
    }
    void pushStream(std::vector<std::string> lines) {
        m_streamReplies.push_back(std::move(lines));
    }

    void setTimeout(int) override {}
    void abort() override {
        ++m_abortCalls;
        if (m_inFlight) m_aborted.store(true);
    }

    CLFHttpResponse postJson(const std::string&, const std::string& body) override {
        ++m_syncCalls;
        m_lastBodies.push_back(body);
        m_inFlight = true;
        m_aborted.store(false);
        struct InFlightGuard {
            bool& flag;
            ~InFlightGuard() { flag = false; }
        } guard{m_inFlight};
        if (m_onSyncCall) m_onSyncCall();
        if (m_aborted.load()) {
            CLFHttpResponse r;
            r.m_wasAborted = true;
            return r;
        }
        if (m_syncReplies.empty()) {
            expect(false) << "TurnMockHttp: sync response queue exhausted";
            throw std::runtime_error("TurnMockHttp: sync response queue exhausted");
        }
        CLFHttpResponse r = m_syncReplies.front();
        m_syncReplies.pop_front();
        return r;
    }

    CLFHttpResponse postJsonStream(
        const std::string&, const std::string& body,
        std::function<void(const std::string&)> onLine) override {
        ++m_streamCalls;
        m_lastBodies.push_back(body);
        m_inFlight = true;
        m_aborted.store(false);
        struct InFlightGuard {
            bool& flag;
            ~InFlightGuard() { flag = false; }
        } guard{m_inFlight};
        if (m_streamReplies.empty()) {
            expect(false) << "TurnMockHttp: stream response queue exhausted";
            throw std::runtime_error("TurnMockHttp: stream response queue exhausted");
        }
        auto lines = m_streamReplies.front();
        m_streamReplies.pop_front();
        int idx = 0;
        for (const auto& line : lines) {
            if (m_aborted.load()) {
                CLFHttpResponse r;
                r.m_wasAborted = true;
                return r;
            }
            onLine(line);
            if (idx == m_hookAfterLine && m_onLineHook) m_onLineHook();
            ++idx;
        }
        return {200, "", ""};
    }

private:
    bool m_inFlight = false;
    std::atomic<bool> m_aborted{false};
};

// 只需 onInterrupt 记录/触发 + 其余通道空实现（纯虚必须实现）
class TurnMockOutput final : public ICLFOutput {
public:
    void emitContent(const std::string&) override {}
    void emitRaw(const std::string&) override {}
    void emitStyledLine(const std::string&, LineStyle) override {}
    void setStatus(const std::string&, int, int) override {}
    void setStatusTextOnly(const std::string&) override {}
    bool confirm(const std::string&) override { return false; }
    void onInterrupt(std::function<void()> callback) override { m_cb = std::move(callback); }
    void showProgress(const std::vector<std::string>&) override {}
    void finishProgress(const std::string&) override {}
    void emitError(const std::string&) override {}
    void appendThinking(const std::string&) override {}
    void clearThinking() override {}

    bool hasCallback() const { return static_cast<bool>(m_cb); }
    void fireInterrupt() { if (m_cb) { auto cb = m_cb; cb(); } }

private:
    std::function<void()> m_cb;
};

CLFAgentConfig baseConfig(bool stream) {
    CLFAgentConfig cfg;
    cfg.m_apiKey = "test-key";
    cfg.m_modelName = "test-model";
    cfg.m_stream = stream;
    cfg.m_securityMode = "edit";
    cfg.m_maxToolCallIterations = 8;
    return cfg;
}

struct TurnHarness {
    std::shared_ptr<TurnMockHttp> m_mock = std::make_shared<TurnMockHttp>();
    std::unique_ptr<CLFEventBus> m_bus;
    std::vector<CLFAgentEvent> m_events;
    std::unique_ptr<CLFAgentLoop> m_agent;

    explicit TurnHarness(const CLFAgentConfig& cfg) {
        m_bus = std::make_unique<CLFEventBus>(/*startThread=*/false);
        m_bus->subscribe([this](const CLFAgentEvent& ev) { m_events.push_back(ev); },
                         ChannelPolicy::Lossless);
        m_agent = std::make_unique<CLFAgentLoop>(cfg, m_mock);
        m_agent->setEventBus(m_bus.get());
    }

    CLFTurnOutcome run(const CLFTurnInput& input) {
        m_events.clear();
        CLFTurnOutcome out = m_agent->runTurnEx(input);
        m_bus->drainAll();
        return out;
    }

    int countEvents(CLFEventType type) const {
        int n = 0;
        for (const auto& ev : m_events) if (ev.m_type == type) ++n;
        return n;
    }
    const CLFAgentEvent* findEvent(CLFEventType type) const {
        for (const auto& ev : m_events) if (ev.m_type == type) return &ev;
        return nullptr;
    }
};

std::string stopBody(const std::string& content, const std::string& finish = "stop") {
    nlohmann::json message;
    message["role"] = "assistant";
    message["content"] = content;
    nlohmann::json choice;
    choice["message"] = std::move(message);
    choice["finish_reason"] = finish;
    nlohmann::json body;
    body["choices"] = nlohmann::json::array({std::move(choice)});
    return body.dump();
}

std::string toolCallBody(const std::string& name, const std::string& id) {
    nlohmann::json fn;
    fn["name"] = name;
    fn["arguments"] = "{}";
    nlohmann::json tc;
    tc["id"] = id;
    tc["type"] = "function";
    tc["function"] = std::move(fn);
    nlohmann::json message;
    message["role"] = "assistant";
    message["content"] = nullptr;
    message["tool_calls"] = nlohmann::json::array({std::move(tc)});
    nlohmann::json choice;
    choice["message"] = std::move(message);
    choice["finish_reason"] = "tool_calls";
    nlohmann::json body;
    body["choices"] = nlohmann::json::array({std::move(choice)});
    return body.dump();
}

std::vector<std::string> contentStream(const std::string& first,
                                       const std::string& second) {
    return {
        "data: {\"choices\":[{\"delta\":{\"content\":\"" + first + "\"}}]}",
        "data: {\"choices\":[{\"delta\":{\"content\":\"" + second + "\"}}]}",
        "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}",
        "data: [DONE]"
    };
}

std::vector<CLFMessage> nonSystemMessages(const CLFAgentLoop& agent) {
    std::vector<CLFMessage> out;
    for (const auto& m : agent.getContext().getMessages()) {
        if (m.m_role != "system") out.push_back(m);
    }
    return out;
}

std::vector<nlohmann::json> readJsonLines(const std::string& path) {
    std::vector<nlohmann::json> lines;
    // 测试标题/目录为 ASCII；C++20 用 u8string 构造 path，避开已弃用 u8path 告警
    std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())));
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        try { lines.push_back(nlohmann::json::parse(line)); } catch (...) {}
    }
    return lines;
}

} // anonymous namespace

const boost::ut::suite<"CLFTurnOutcome"> tests = [] {
    "E1 Completed：stream=true 时 m_text 仍有完整最终全文 + 输入已提交"_test = [] {
        TurnHarness h(baseConfig(true));
        h.m_mock->pushStream(contentStream("stream ", "final answer"));
        CLFTurnInput input;
        input.m_text = "hi";
        const CLFTurnOutcome out = h.run(input);
        expect(out.m_status == CLFTurnOutcome::Status::Completed);
        expect(out.m_text == std::string("stream final answer"));
        expect(out.m_error.empty());
        expect(out.m_inputCommitted);
        expect(h.countEvents(CLFEventType::TurnFinished) == 1_i);
        const CLFAgentEvent* finished = h.findEvent(CLFEventType::TurnFinished);
        expect(finished != nullptr);
        if (finished) expect(finished->m_text == std::string("stream final answer"));
    };

    "E2a 摘要期中断：Interrupted + m_inputCommitted=false + 消息未进上下文"_test = [] {
        CLFAgentConfig cfg = baseConfig(false);
        cfg.m_contextCompression = true;
        cfg.m_maxContextWindow = 64;          // 剩余窗口低于阈值 → shouldSummarize 恒真
        cfg.m_autoSummaryThreshold = 4000;    // 仍需 turnsSinceLast>=10 才在 prepareTurn 触发
        TurnHarness h(cfg);
        TurnMockOutput out;
        h.m_agent->setOutput(&out);

        for (int i = 1; i <= 10; ++i) {
            h.m_mock->pushSync(stopBody("ok" + std::to_string(i)));
            CLFTurnInput in;
            in.m_text = "u" + std::to_string(i);
            const CLFTurnOutcome o = h.run(in);
            expect(o.m_status == CLFTurnOutcome::Status::Completed);
        }
        expect(h.m_mock->m_syncCalls == 10_i);
        const std::size_t before = h.m_agent->getContext().getMessages().size();

        // 第 11 回合 prepareTurn 进入自动摘要：摘要的同步 HTTP 在途中触发父级 ESC
        h.m_mock->m_onSyncCall = [&out] { out.fireInterrupt(); };
        CLFTurnInput in11;
        in11.m_text = "u11";
        const CLFTurnOutcome r = h.run(in11);

        expect(r.m_status == CLFTurnOutcome::Status::Interrupted);
        expect(!r.m_inputCommitted);
        expect(r.m_text.empty());
        expect(h.m_agent->getContext().getMessages().size() == before);
        expect(h.m_mock->m_syncCalls == 11_i);   // 只发了摘要请求，主请求未发
        const CLFAgentEvent* started = h.findEvent(CLFEventType::TurnStarted);
        expect(started != nullptr);
        if (started) expect(started->m_text == std::string("u11"));
        const CLFAgentEvent* interrupted = h.findEvent(CLFEventType::Interrupted);
        expect(interrupted != nullptr);
        if (interrupted) expect(!interrupted->m_inputCommitted);
        expect(h.countEvents(CLFEventType::TurnFailed) == 0_i);
    };

    "E2b 提交后中断：Interrupted + m_inputCommitted=true"_test = [] {
        TurnHarness h(baseConfig(true));
        TurnMockOutput out;
        h.m_agent->setOutput(&out);
        h.m_mock->m_hookAfterLine = 1;   // 第二行 content 后触发（同既有 T6a）
        h.m_mock->m_onLineHook = [&out] { out.fireInterrupt(); };
        h.m_mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"a\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"content\":\"b\"}}]}",
            "data: [DONE]"
        });
        CLFTurnInput input;
        input.m_text = "hello";
        const CLFTurnOutcome r = h.run(input);

        expect(r.m_status == CLFTurnOutcome::Status::Interrupted);
        expect(r.m_inputCommitted);
        expect(r.m_error.empty());
        const CLFAgentEvent* interrupted = h.findEvent(CLFEventType::Interrupted);
        expect(interrupted != nullptr);
        if (interrupted) expect(interrupted->m_inputCommitted);
        expect(h.countEvents(CLFEventType::TurnFailed) == 0_i);
        const auto msgs = nonSystemMessages(*h.m_agent);
        expect(!msgs.empty());
        if (!msgs.empty()) expect(msgs.front().m_content == std::string("hello"));
    };

    "E3 Error：status+m_error 非空+TurnFailed 事件（turnId/errorText 一致）"_test = [] {
        TurnHarness h(baseConfig(false));
        h.m_mock->pushSync(
            R"({"choices":[{"message":{"role":"assistant","content":"partial"},"finish_reason":"bogus"}]})");
        CLFTurnInput input;
        input.m_text = "trigger error";
        const CLFTurnOutcome r = h.run(input);

        expect(r.m_status == CLFTurnOutcome::Status::Error);
        expect(!r.m_error.empty());
        expect(r.m_error.find("Unexpected finish_reason") != std::string::npos);
        expect(r.m_error.find("bogus") != std::string::npos);
        expect(r.m_inputCommitted);
        expect(r.m_text.empty());
        expect(h.countEvents(CLFEventType::TurnFailed) == 1_i);
        const CLFAgentEvent* failed = h.findEvent(CLFEventType::TurnFailed);
        const CLFAgentEvent* started = h.findEvent(CLFEventType::TurnStarted);
        expect(failed != nullptr);
        expect(started != nullptr);
        if (failed) {
            expect(failed->m_errorText == r.m_error);
            expect(!failed->m_errorText.empty());
            if (started) expect(failed->m_turnId == started->m_turnId);
        }
        bool sawErrorStatus = false;
        for (const auto& ev : h.m_events) {
            if (ev.m_type == CLFEventType::StatusChanged &&
                ev.m_statusKind == static_cast<int>(ICLFOutput::StatusKind::Error)) {
                sawErrorStatus = true;
            }
        }
        expect(sawErrorStatus);
    };

    "E4 CapReached：触顶返回 CapReached + 收尾全文 + 已提交"_test = [] {
        CLFAgentConfig cfg = baseConfig(false);
        cfg.m_maxToolCallIterations = 1;
        TurnHarness h(cfg);
        CLFTool echo;
        echo.m_name = "echo";
        echo.m_description = "echo test";
        echo.m_parametersSchema = R"({"type":"object","properties":{"msg":{"type":"string"}}})";
        echo.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        echo.m_handler = [](const std::string& args) { return "Echo:" + args; };
        h.m_agent->registerTool(echo);
        h.m_mock->pushSync(toolCallBody("echo", "call_cap_1"));
        h.m_mock->pushSync(stopBody("wrap up summary"));

        CLFTurnInput input;
        input.m_text = "big task";
        const CLFTurnOutcome r = h.run(input);

        expect(r.m_status == CLFTurnOutcome::Status::CapReached);
        expect(r.m_text == std::string("wrap up summary"));
        expect(r.m_error.empty());
        expect(r.m_inputCommitted);
        expect(h.m_mock->m_syncCalls == 2_i);   // 主循环 1 次 + wrap-up 同步 1 次
    };

    "E5 notices：先于用户消息进上下文且 TurnStarted.m_notices 一致；空文本合成回合无空 user"_test = [] {
        {
            TurnHarness h(baseConfig(false));
            h.m_mock->pushSync(stopBody("ack"));
            CLFTurnInput input;
            input.m_text = "please handle";
            input.m_notices = {{"sub-11111111", "notice one"}, {"sub-22222222", "notice two"}};
            const CLFTurnOutcome r = h.run(input);
            expect(r.m_status == CLFTurnOutcome::Status::Completed);
            expect(r.m_inputCommitted);

            const auto msgs = nonSystemMessages(*h.m_agent);
            expect(msgs.size() == 4_ul);   // notice1 + notice2 + user + assistant
            if (msgs.size() == 4_ul) {
                expect(msgs[0].m_role == std::string("user"));
                expect(msgs[0].m_content == std::string("notice one"));
                expect(msgs[0].m_subtype == std::string("subagent-notice"));
                expect(msgs[0].m_taskId == std::string("sub-11111111"));
                expect(msgs[1].m_content == std::string("notice two"));
                expect(msgs[1].m_subtype == std::string("subagent-notice"));
                expect(msgs[1].m_taskId == std::string("sub-22222222"));
                expect(msgs[2].m_role == std::string("user"));
                expect(msgs[2].m_content == std::string("please handle"));
                expect(msgs[2].m_subtype.empty());
                expect(msgs[2].m_taskId.empty());
                expect(msgs[3].m_role == std::string("assistant"));
                expect(msgs[3].m_content == std::string("ack"));
            }
            const CLFAgentEvent* started = h.findEvent(CLFEventType::TurnStarted);
            expect(started != nullptr);
            if (started) {
                expect(started->m_text == std::string("please handle"));
                expect(started->m_notices.size() == 2_ul);
                if (started->m_notices.size() == 2_ul) {
                    expect(started->m_notices[0].m_taskId == std::string("sub-11111111"));
                    expect(started->m_notices[0].m_text == std::string("notice one"));
                    expect(started->m_notices[1].m_taskId == std::string("sub-22222222"));
                    expect(started->m_notices[1].m_text == std::string("notice two"));
                }
            }
            // 请求序列化不带内部来源字段：API 看到的仍是普通 user 消息
            expect(!h.m_mock->m_lastBodies.empty());
            if (!h.m_mock->m_lastBodies.empty()) {
                const std::string& body = h.m_mock->m_lastBodies.back();
                expect(body.find("notice one") != std::string::npos);
                expect(body.find("subagent-notice") == std::string::npos);
                expect(body.find("sub-11111111") == std::string::npos);
                expect(body.find("\"subtype\"") == std::string::npos);
                expect(body.find("\"taskId\"") == std::string::npos);
            }
        }
        {
            // 空文本合成回合：通知先入上下文；不产生空 user 消息
            TurnHarness h(baseConfig(false));
            h.m_mock->pushSync(stopBody("synthetic answer"));
            CLFTurnInput input;
            input.m_text = "";
            input.m_notices = {{"sub-33333333", "only notice"}};
            const CLFTurnOutcome r = h.run(input);
            expect(r.m_status == CLFTurnOutcome::Status::Completed);
            expect(r.m_inputCommitted);
            const auto msgs = nonSystemMessages(*h.m_agent);
            expect(msgs.size() == 2_ul);   // notice + assistant（无空 user）
            if (msgs.size() == 2_ul) {
                expect(msgs[0].m_role == std::string("user"));
                expect(msgs[0].m_content == std::string("only notice"));
                expect(msgs[0].m_subtype == std::string("subagent-notice"));
                expect(msgs[0].m_taskId == std::string("sub-33333333"));
                expect(msgs[1].m_role == std::string("assistant"));
                expect(msgs[1].m_content == std::string("synthetic answer"));
            }
            const CLFAgentEvent* started = h.findEvent(CLFEventType::TurnStarted);
            expect(started != nullptr);
            if (started) {
                expect(started->m_text.empty());
                expect(started->m_notices.size() == 1_ul);
            }
        }
    };

    "E6 runTurn 兼容壳：stream 完成返空 / sync 返文本 / 错误前缀逐字保留"_test = [] {
        {
            TurnHarness h(baseConfig(true));
            h.m_mock->pushStream(contentStream("stream ", "answer"));
            const std::string s = h.m_agent->runTurn("hi");
            h.m_bus->drainAll();
            expect(s.empty());
        }
        {
            TurnHarness h(baseConfig(false));
            h.m_mock->pushSync(stopBody("sync answer"));
            const std::string s = h.m_agent->runTurn("hi");
            h.m_bus->drainAll();
            expect(s == std::string("sync answer"));
        }
        {
            TurnHarness h(baseConfig(false));
            h.m_mock->pushSync(
                R"({"choices":[{"message":{"role":"assistant","content":"partial"},"finish_reason":"bogus"}]})");
            const std::string s = h.m_agent->runTurn("bad");
            h.m_bus->drainAll();
            expect(s == std::string("[Error] Unexpected finish_reason: 'bogus'"));
        }
        {
            // CapReached 兼容：sync 仍返最终全文，stream 返空
            CLFAgentConfig cfg = baseConfig(false);
            cfg.m_maxToolCallIterations = 1;
            TurnHarness h(cfg);
            CLFTool echo;
            echo.m_name = "echo";
            echo.m_risk = CLF::CLFCore::CLFToolRisk::Read;
            echo.m_handler = [](const std::string& args) { return "Echo:" + args; };
            h.m_agent->registerTool(echo);
            h.m_mock->pushSync(toolCallBody("echo", "call_cap_2"));
            h.m_mock->pushSync(stopBody("cap answer"));
            const std::string s = h.m_agent->runTurn("go");
            h.m_bus->drainAll();
            expect(s == std::string("cap answer"));
        }
    };

    "E7 sticky 预取消：不发请求/不提交输入/无 TurnStarted；下一次正常回合不被误伤"_test = [] {
        TurnHarness h(baseConfig(false));
        const std::size_t before = h.m_agent->getContext().getMessages().size();
        h.m_agent->requestInterrupt();
        CLFTurnInput input;
        input.m_text = "should not start";
        const CLFTurnOutcome r = h.run(input);

        expect(r.m_status == CLFTurnOutcome::Status::Interrupted);
        expect(!r.m_inputCommitted);
        expect(r.m_text.empty());
        expect(h.m_mock->m_syncCalls == 0_i);
        expect(h.m_mock->m_streamCalls == 0_i);
        expect(h.m_agent->getContext().getMessages().size() == before);
        expect(h.countEvents(CLFEventType::TurnStarted) == 0_i);
        expect(h.countEvents(CLFEventType::TurnFailed) == 0_i);
        expect(h.countEvents(CLFEventType::Interrupted) == 1_i);
        const CLFAgentEvent* interrupted = h.findEvent(CLFEventType::Interrupted);
        if (interrupted) expect(!interrupted->m_inputCommitted);

        // sticky 已消费：下一次正常调用恢复，不需要重启 AgentLoop
        h.m_mock->pushSync(stopBody("after cancel"));
        CLFTurnInput next;
        next.m_text = "next turn";
        const CLFTurnOutcome r2 = h.run(next);
        expect(r2.m_status == CLFTurnOutcome::Status::Completed);
        expect(r2.m_text == std::string("after cancel"));
        expect(r2.m_inputCommitted);
        expect(h.m_mock->m_syncCalls == 1_i);
    };

    "E8 空文本：不 addMessage(assistant, \"\")；writer 不写空 assistant"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_turn_outcome_e8_"};
        TurnHarness h(baseConfig(false));
        h.m_agent->setHistoryDir(dir.string());
        const std::string path = h.m_agent->beginSessionFile("empty final");
        expect(!path.empty());
        CLFSessionWriter writer(h.m_bus.get(),
                                [&h] { return h.m_agent->getActiveSessionFile(); },
                                /*startThread=*/false);
        h.m_mock->pushSync(stopBody(""));
        CLFTurnInput input;
        input.m_text = "empty reply";
        const CLFTurnOutcome r = h.run(input);

        expect(r.m_status == CLFTurnOutcome::Status::Completed);
        expect(r.m_text.empty());
        expect(r.m_inputCommitted);
        const auto msgs = nonSystemMessages(*h.m_agent);
        expect(msgs.size() == 1_ul);   // 只有 user；没有空 assistant
        if (!msgs.empty()) {
            expect(msgs[0].m_role == std::string("user"));
            expect(msgs[0].m_content == std::string("empty reply"));
        }

        expect(writer.pumpOnce() > 0_ul);
        const auto lines = readJsonLines(path);
        expect(lines.size() == 2_ul);   // header + turn（无 event_log）
        if (lines.size() == 2_ul) {
            expect(lines[1]["type"] == "turn");
            const auto& outMsgs = lines[1]["messages"];
            expect(outMsgs.size() == 1_ul);   // writer 侧也没有空 assistant
            if (!outMsgs.empty()) {
                expect(outMsgs[0]["role"] == "user");
                expect(outMsgs[0]["content"] == "empty reply");
            }
        }
    };

    "E9 setOutput(nullptr)：旧 output 的 onInterrupt 被解绑；空 output 回合仍可正常完成"_test = [] {
        TurnHarness h(baseConfig(false));
        TurnMockOutput out;
        h.m_agent->setOutput(&out);
        expect(out.hasCallback());
        h.m_agent->setOutput(nullptr);
        expect(!out.hasCallback());
        out.fireInterrupt();   // 无回调，安全 no-op

        h.m_mock->pushSync(stopBody("ok without output"));
        CLFTurnInput input;
        input.m_text = "go";
        const CLFTurnOutcome r = h.run(input);
        expect(r.m_status == CLFTurnOutcome::Status::Completed);
        expect(r.m_text == std::string("ok without output"));
        expect(r.m_inputCommitted);
    };

    "R1 Repl 打印规则：Completed/CapReached 非流式打印全文；Error 一律带前缀；Interrupted 不打印"_test = [] {
        CLFTurnOutcome o;
        o.m_status = CLFTurnOutcome::Status::Completed;
        o.m_text = "final text";
        expect(CLF::CLFTUI::replTurnOutputText(o, false) == std::string("final text"));
        expect(CLF::CLFTUI::replTurnOutputText(o, true).empty());

        o.m_status = CLFTurnOutcome::Status::CapReached;
        expect(CLF::CLFTUI::replTurnOutputText(o, false) == std::string("final text"));
        expect(CLF::CLFTUI::replTurnOutputText(o, true).empty());

        o.m_status = CLFTurnOutcome::Status::Error;
        o.m_text = "ignored";
        o.m_error = "boom";
        expect(CLF::CLFTUI::replTurnOutputText(o, false) == std::string("[Error] boom"));
        expect(CLF::CLFTUI::replTurnOutputText(o, true) == std::string("[Error] boom"));

        o.m_status = CLFTurnOutcome::Status::Interrupted;
        o.m_error.clear();
        expect(CLF::CLFTUI::replTurnOutputText(o, false).empty());
        expect(CLF::CLFTUI::replTurnOutputText(o, true).empty());

        o.m_status = CLFTurnOutcome::Status::Completed;
        o.m_text.clear();
        expect(CLF::CLFTUI::replTurnOutputText(o, false).empty());
        expect(CLF::CLFTUI::replTurnOutputText(o, true).empty());
    };

    "BN-01/02 jobNotices：subagent→job→user 顺序、subtype/taskId、TurnStarted 一致、请求体不带内部来源；空文本合成无空 user"_test = [] {
        {
            TurnHarness h(baseConfig(false));
            h.m_mock->pushSync(stopBody("ack-bg"));
            CLFTurnInput input;
            input.m_text = "user after jobs";
            input.m_notices = {{"sub-aaaaaaaa", "sub-notice-text"}};
            input.m_jobNotices = {{"job-11111111", "job-notice-one"}, {"job-22222222", "job-notice-two"}};
            const CLFTurnOutcome r = h.run(input);
            expect(r.m_status == CLFTurnOutcome::Status::Completed);
            expect(r.m_inputCommitted);
            const auto msgs = nonSystemMessages(*h.m_agent);
            expect(msgs.size() == 5_ul);   // sub + job1 + job2 + user + assistant
            if (msgs.size() == 5_ul) {
                expect(msgs[0].m_subtype == std::string("subagent-notice"));
                expect(msgs[0].m_taskId == std::string("sub-aaaaaaaa"));
                expect(msgs[1].m_role == std::string("user"));
                expect(msgs[1].m_content == std::string("job-notice-one"));
                expect(msgs[1].m_subtype == std::string("background-job-notice"));
                expect(msgs[1].m_taskId == std::string("job-11111111"));
                expect(msgs[2].m_content == std::string("job-notice-two"));
                expect(msgs[2].m_subtype == std::string("background-job-notice"));
                expect(msgs[2].m_taskId == std::string("job-22222222"));
                expect(msgs[3].m_role == std::string("user"));
                expect(msgs[3].m_content == std::string("user after jobs"));
                expect(msgs[3].m_subtype.empty());
                expect(msgs[4].m_role == std::string("assistant"));
                expect(msgs[4].m_content == std::string("ack-bg"));
            }
            const CLFAgentEvent* started = h.findEvent(CLFEventType::TurnStarted);
            expect(started != nullptr);
            if (started) {
                expect(started->m_text == std::string("user after jobs"));
                expect(started->m_notices.size() == 1_ul);
                expect(started->m_jobNotices.size() == 2_ul);
                if (started->m_jobNotices.size() == 2_ul) {
                    expect(started->m_jobNotices[0].m_taskId == std::string("job-11111111"));
                    expect(started->m_jobNotices[0].m_text == std::string("job-notice-one"));
                    expect(started->m_jobNotices[1].m_taskId == std::string("job-22222222"));
                }
            }
            expect(!h.m_mock->m_lastBodies.empty());
            if (!h.m_mock->m_lastBodies.empty()) {
                const std::string& body = h.m_mock->m_lastBodies.back();
                expect(body.find("job-notice-one") != std::string::npos);
                expect(body.find("background-job-notice") == std::string::npos);
                expect(body.find("job-11111111") == std::string::npos);
                expect(body.find("\"subtype\"") == std::string::npos);
                expect(body.find("\"taskId\"") == std::string::npos);
            }
        }
        {
            // 空文本合成回合：仅 job 通知，不产生空 user
            TurnHarness h(baseConfig(false));
            h.m_mock->pushSync(stopBody("synthetic-bg"));
            CLFTurnInput input;
            input.m_text = "";
            input.m_jobNotices = {{"job-33333333", "only-job-notice"}};
            const CLFTurnOutcome r = h.run(input);
            expect(r.m_status == CLFTurnOutcome::Status::Completed);
            expect(r.m_inputCommitted);
            const auto msgs = nonSystemMessages(*h.m_agent);
            expect(msgs.size() == 2_ul);   // job notice + assistant
            if (msgs.size() == 2_ul) {
                expect(msgs[0].m_role == std::string("user"));
                expect(msgs[0].m_content == std::string("only-job-notice"));
                expect(msgs[0].m_subtype == std::string("background-job-notice"));
                expect(msgs[0].m_taskId == std::string("job-33333333"));
                expect(msgs[1].m_role == std::string("assistant"));
                expect(msgs[1].m_content == std::string("synthetic-bg"));
            }
            const CLFAgentEvent* started = h.findEvent(CLFEventType::TurnStarted);
            expect(started != nullptr);
            if (started) {
                expect(started->m_text.empty());
                expect(started->m_jobNotices.size() == 1_ul);
            }
        }
    };
};

int main() {}
