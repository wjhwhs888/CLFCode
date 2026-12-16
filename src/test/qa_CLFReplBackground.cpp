// qa_CLFReplBackground.cpp — B 后台完成 → Repl poll → 合成回合 / autoWake off 排队 注入
// 覆盖 BR-01（自动唤醒提交一次）、BR-02（off 摘要+下次用户输入注入）、BR-03 busy 不 drain 部分。

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFTUI/CLFAsyncSubmit.hpp"
#include "CLFTUI/CLFRepl.hpp"
#include "CLFNetwork/ICLFHttpClient.hpp"
#include "CLFTypes/ICLFOutput.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFAgentLoop;
using CLF::CLFCore::CLFAsyncTaskStatus;
using CLF::CLFCore::CLFBackgroundShellManager;
using CLF::CLFCore::CLFBackgroundShellOptions;
using CLF::CLFCore::CLFExecResult;
using CLF::CLFCore::CLFExecSpec;
using CLF::CLFCore::CLFMessage;
using CLF::CLFTypes::ICLFOutput;

namespace {

bool waitUntil(const std::function<bool()>& pred, int ms = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return pred();
}

std::string stopJson(const std::string& content) {
    nlohmann::json msg{{"role", "assistant"}, {"content", content}};
    nlohmann::json choice{{"message", msg}, {"finish_reason", "stop"}};
    nlohmann::json body{{"choices", nlohmann::json::array({choice})}};
    return body.dump();
}

class QueueHttp final : public CLF::CLFNetwork::ICLFHttpClient {
public:
    std::deque<CLF::CLFNetwork::CLFHttpResponse> q;
    int syncCalls = 0;
    void pushStop(const std::string& content) {
        CLF::CLFNetwork::CLFHttpResponse r;
        r.m_statusCode = 200;
        r.m_body = stopJson(content);
        q.push_back(r);
    }
    void setTimeout(int) override {}
    void abort() override {}
    CLF::CLFNetwork::CLFHttpResponse postJson(const std::string&, const std::string&) override {
        ++syncCalls;
        if (q.empty()) throw std::runtime_error("QueueHttp exhausted");
        auto r = q.front(); q.pop_front(); return r;
    }
    CLF::CLFNetwork::CLFHttpResponse postJsonStream(
        const std::string&, const std::string&, std::function<void(const std::string&)>) override {
        throw std::runtime_error("QueueHttp: stream not expected");
    }
};

struct MockOutput final : ICLFOutput {
    std::mutex mu;
    std::vector<std::string> contents;
    void emitContent(const std::string& t) override { std::lock_guard<std::mutex> lk(mu); contents.push_back(t); }
    void emitRaw(const std::string&) override {}
    void emitStyledLine(const std::string&, LineStyle) override {}
    void setStatus(const std::string&, int, int) override {}
    void setStatusTextOnly(const std::string&) override {}
    bool confirm(const std::string&) override { return false; }
    void onInterrupt(std::function<void()>) override {}
    void showProgress(const std::vector<std::string>&) override {}
    void finishProgress(const std::string&) override {}
    void emitError(const std::string&) override {}
    void appendThinking(const std::string&) override {}
    void clearThinking() override {}
    std::string joined() {
        std::lock_guard<std::mutex> lk(mu);
        std::string all;
        for (const auto& c : contents) all += c;
        return all;
    }
};

CLFExecResult okResult() {
    CLFExecResult r;
    r.m_exitCode = 0;
    r.m_stdout = "bg-out";
    return r;
}

std::vector<CLFMessage> nonSystem(const CLFAgentLoop& agent) {
    std::vector<CLFMessage> out;
    for (const auto& m : agent.getContext().getMessages()) {
        if (m.m_role != "system") out.push_back(m);
    }
    return out;
}

} // anonymous namespace

const boost::ut::suite<"CLFReplBackground"> tests = [] {
    "BR-01 autoWake=true：poll 取完成→合成回合注入通知→已提交清空不重复"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_repl_bg_on_"};
        auto http = std::make_shared<QueueHttp>();
        http->pushStop("bg-answer-1");
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_stream = false;
        CLFAgentLoop agent(cfg, http);
        MockOutput out;
        CLFBackgroundShellOptions opts;
        CLFBackgroundShellManager mgr(opts, [](const CLFExecSpec&, const std::function<bool()>&) {
            return okResult();
        });
        CLF::CLFTUI::CLFRepl repl(agent, dir.string(), &out, nullptr, &mgr);
        std::string id, err;
        expect(mgr.launch("echo repl-one", "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        expect(mgr.hasCompletions());

        CLF::CLFTUI::CLFAsyncSubmit submit;
        expect(repl.pollBackgroundWake(submit));
        submit.join();
        expect(mgr.takeCompletions().empty());
        expect(http->syncCalls == 1);
        expect(out.joined().find("bg-answer-1") != std::string::npos);
        const auto msgs = nonSystem(agent);
        // job notice + assistant（无空 user）—— 合成回合 m_text 为空
        expect(msgs.size() == 2_ul);
        if (msgs.size() == 2_ul) {
            expect(msgs[0].m_role == std::string("user"));
            expect(msgs[0].m_subtype == std::string("background-job-notice"));
            expect(msgs[0].m_taskId == id);
            expect(msgs[1].m_role == std::string("assistant"));
            expect(msgs[1].m_content == std::string("bg-answer-1"));
        }
        // 第二次 poll 不重复注入/不新开回合
        CLF::CLFTUI::CLFAsyncSubmit submit2;
        expect(!repl.pollBackgroundWake(submit2));
        submit2.join();
        expect(http->syncCalls == 1);
        expect(nonSystem(agent).size() == 2_ul);
    };

    "BR-02 autoWake=false：摘要打印不启动回合；下次用户输入同回合注入通知并落 context"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_repl_bg_off_"};
        auto http = std::make_shared<QueueHttp>();
        http->pushStop("answer-after-user");
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_stream = false;
        CLFAgentLoop agent(cfg, http);
        MockOutput out;
        CLFBackgroundShellOptions opts;
        CLFBackgroundShellManager mgr(opts, [](const CLFExecSpec&, const std::function<bool()>&) {
            return okResult();
        });
        mgr.setAutoWake(false);
        CLF::CLFTUI::CLFRepl repl(agent, dir.string(), &out, nullptr, &mgr);
        std::string id, err;
        expect(mgr.launch("echo repl-off", "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));

        CLF::CLFTUI::CLFAsyncSubmit submit;
        expect(!repl.pollBackgroundWake(submit));
        submit.join();
        expect(http->syncCalls == 0);   // 没启动回合
        expect(out.joined().find("结果将在下次输入时提供") != std::string::npos);
        expect(out.joined().find(id) != std::string::npos);
        expect(nonSystem(agent).empty());

        // 普通用户输入：pending 通知在同回合注入，位于用户文本之前
        repl.submit("hi after bg");
        expect(http->syncCalls == 1);
        const auto msgs = nonSystem(agent);
        expect(msgs.size() == 3_ul);   // job notice + user + assistant
        if (msgs.size() == 3_ul) {
            expect(msgs[0].m_subtype == std::string("background-job-notice"));
            expect(msgs[0].m_taskId == id);
            expect(msgs[1].m_role == std::string("user"));
            expect(msgs[1].m_content == std::string("hi after bg"));
            expect(msgs[1].m_subtype.empty());
            expect(msgs[2].m_role == std::string("assistant"));
            expect(msgs[2].m_content == std::string("answer-after-user"));
        }
        // 已提交 → pending 清空，再次 poll 不注入
        CLF::CLFTUI::CLFAsyncSubmit submit2;
        expect(!repl.pollBackgroundWake(submit2));
        submit2.join();
        expect(nonSystem(agent).size() == 3_ul);
    };

    "BR-03 busy：asyncSubmit busy 时 poll 返回 false 不 drain；idle 再 poll 正常唤醒"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_repl_bg_busy_"};
        auto http = std::make_shared<QueueHttp>();
        http->pushStop("busy-then-ok");
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_stream = false;
        CLFAgentLoop agent(cfg, http);
        MockOutput out;
        CLFBackgroundShellOptions opts;
        CLFBackgroundShellManager mgr(opts, [](const CLFExecSpec&, const std::function<bool()>&) {
            return okResult();
        });
        CLF::CLFTUI::CLFRepl repl(agent, dir.string(), &out, nullptr, &mgr);
        std::string id, err;
        expect(mgr.launch("echo repl-busy", "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));

        CLF::CLFTUI::CLFAsyncSubmit submit;
        std::atomic<bool> release{false};
        std::atomic<bool> started{false};
        submit.launch([&] {
            started = true;
            while (!release.load()) std::this_thread::sleep_for(1ms);
        });
        expect(waitUntil([&] { return started.load(); }));
        expect(submit.busy());
        expect(!repl.pollBackgroundWake(submit));   // busy：不 drain
        expect(mgr.hasCompletions());               // 完成仍留队列
        release = true;
        submit.join();
        expect(!submit.busy());
        expect(repl.pollBackgroundWake(submit));    // idle：正常取并唤醒
        submit.join();
        expect(http->syncCalls == 1);
        expect(out.joined().find("busy-then-ok") != std::string::npos);
        expect(nonSystem(agent).size() == 2_ul);
    };

    "BR-06 autoWake off 的 pending：/background on 后再次 poll 才启动合成回合"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_repl_bg_toggle_"};
        auto http = std::make_shared<QueueHttp>();
        http->pushStop("after-toggle-answer");
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_stream = false;
        CLFAgentLoop agent(cfg, http);
        MockOutput out;
        CLFBackgroundShellOptions opts;
        CLFBackgroundShellManager mgr(opts, [](const CLFExecSpec&, const std::function<bool()>&) {
            return okResult();
        });
        mgr.setAutoWake(false);
        CLF::CLFTUI::CLFRepl repl(agent, dir.string(), &out, nullptr, &mgr);
        std::string id, err;
        expect(mgr.launch("echo toggle", "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        CLF::CLFTUI::CLFAsyncSubmit submit;
        expect(!repl.pollBackgroundWake(submit));
        submit.join();
        expect(http->syncCalls == 0);
        expect(out.joined().find("结果将在下次输入时提供") != std::string::npos);

        repl.submit("/background on");
        expect(mgr.autoWake());
        CLF::CLFTUI::CLFAsyncSubmit submit2;
        expect(repl.pollBackgroundWake(submit2));
        submit2.join();
        expect(http->syncCalls == 1);
        expect(out.joined().find("after-toggle-answer") != std::string::npos);
        const auto msgs = nonSystem(agent);
        expect(msgs.size() == 2_ul);
        if (msgs.size() == 2_ul) {
            expect(msgs[0].m_subtype == std::string("background-job-notice"));
            expect(msgs[0].m_taskId == id);
        }
    };

    "BR-07 /clear 清 Repl pending/inflight 与 manager 待完成；旧通知不注入新会话"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_repl_bg_clear_"};
        auto http = std::make_shared<QueueHttp>();
        http->pushStop("new-session-answer");
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_stream = false;
        CLFAgentLoop agent(cfg, http);
        MockOutput out;
        CLFBackgroundShellOptions opts;
        CLFBackgroundShellManager mgr(opts, [](const CLFExecSpec&, const std::function<bool()>&) {
            return okResult();
        });
        mgr.setAutoWake(false);
        CLF::CLFTUI::CLFRepl repl(agent, dir.string(), &out, nullptr, &mgr);
        std::string id, err;
        expect(mgr.launch("echo clear-old", "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }));
        CLF::CLFTUI::CLFAsyncSubmit submit;
        expect(!repl.pollBackgroundWake(submit));
        submit.join();
        expect(out.joined().find("结果将在下次输入时提供") != std::string::npos);

        repl.submit("/clear");
        expect(nonSystem(agent).empty());   // closeSessionAndReset 清上下文
        CLF::CLFTUI::CLFAsyncSubmit submit2;
        expect(!repl.pollBackgroundWake(submit2));   // pending 已清、无完成队列
        submit2.join();
        expect(http->syncCalls == 0);

        // 新会话普通输入：不带旧后台通知
        repl.submit("fresh question");
        expect(http->syncCalls == 1);
        const auto msgs = nonSystem(agent);
        expect(msgs.size() == 2_ul);   // user + assistant，无旧 background-job-notice
        if (msgs.size() == 2_ul) {
            expect(msgs[0].m_role == std::string("user"));
            expect(msgs[0].m_content == std::string("fresh question"));
            expect(msgs[0].m_subtype.empty());
            expect(msgs[1].m_role == std::string("assistant"));
        }
    };
};

int main() {
    CLF::CLFCore::CLFLogger::instance().warn("qa_CLFReplBackground start");
}
