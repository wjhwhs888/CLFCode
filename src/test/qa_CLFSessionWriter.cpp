// qa_CLFSessionWriter.cpp — 会话落库订阅者测试（事件化重构分册 2 §六）
// 覆盖：W1 TurnFinished→落库（纯消息无装饰）/ W2 落库失败不阻塞 /
// W3 手动模式缓冲不丢事件 / W4 turn 行 turnId 字段 + event_log 明细
//
// qa 线程纪律：startThread=false（pumpOnce 手动泵——静态期不起后台线程）。

#include <boost/ut.hpp>

#include <fstream>
#include <nlohmann/json.hpp>

#include "CLFTestTempDir.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionFileCtx.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFSessionWriter.hpp"
#include "CLFNetwork/CLFHttpClient.hpp"
#include "CLFTypes/CLFEventBus.hpp"

using namespace boost::ut;
using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventBus;
using CLF::CLFTypes::CLFEventType;
using CLF::CLFCore::CLFSessionFileCtx;
using CLF::CLFCore::CLFSessionWriter;

namespace {

CLFAgentEvent makeEvent(CLFEventType type) {
    CLFAgentEvent ev;
    ev.m_type = type;
    return ev;
}

// 读 jsonl 全部行（nlohmann 对象列表）
std::vector<nlohmann::json> readLines(const std::string& path) {
    std::vector<nlohmann::json> lines;
    std::ifstream f(std::filesystem::u8path(path));
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        try { lines.push_back(nlohmann::json::parse(line)); } catch (...) {}
    }
    return lines;
}

// 端到端最小 HTTP mock（同步路径单响应，无工具）
struct MiniHttp : public CLF::CLFNetwork::ICLFHttpClient {
    CLF::CLFNetwork::CLFHttpResponse postJson(const std::string&, const std::string&) override {
        return {200,
                R"({"choices":[{"message":{"role":"assistant","content":"好"},"finish_reason":"stop"}]})",
                ""};
    }
    CLF::CLFNetwork::CLFHttpResponse postJsonStream(
        const std::string&, const std::string&,
        std::function<void(const std::string&)>) override {
        return {200, "", ""};
    }
    void abort() override {}
    void setTimeout(int) override {}
};

} // anonymous namespace

const boost::ut::suite<"CLFSessionWriter"> tests = [] {
    "W1 TurnFinished 落库：turn 行纯消息无装饰 + user/assistant/tool 齐全"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w1_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("标题测试", "test-model", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                              [&ctx] { return ctx.getActiveSessionFile(); },
                              /*startThread=*/false);

        // 事件序列：TurnStarted → ToolFinished×2 → TurnFinished
        CLFAgentEvent started = makeEvent(CLFEventType::TurnStarted);
        started.m_turnId = "turn-1";
        started.m_text = "帮我查一下";
        bus.publish(started);

        CLFAgentEvent tool1 = makeEvent(CLFEventType::ToolFinished);
        tool1.m_turnId = "turn-1";
        tool1.m_callId = "call_1";
        tool1.m_name = "read_file";
        tool1.m_ok = true;
        tool1.m_summary = "文件内容：hello";
        bus.publish(tool1);

        CLFAgentEvent tool2 = makeEvent(CLFEventType::ToolFinished);
        tool2.m_turnId = "turn-1";
        tool2.m_callId = "call_2";
        tool2.m_name = "get_time";
        tool2.m_ok = true;
        tool2.m_summary = "12:00";
        bus.publish(tool2);

        CLFAgentEvent finished = makeEvent(CLFEventType::TurnFinished);
        finished.m_turnId = "turn-1";
        finished.m_text = "查询完成";   // assistant 最终全文（无 ✻/📋 装饰）
        finished.m_workedSec = 3;
        bus.publish(finished);

        bus.drainAll();   // 双层队列：总线订阅队列 → writer 内部队列
expect(writer.pumpOnce() == 4_u);

        const auto lines = readLines(path);
        // header + turn + event_log×2
        expect(lines.size() == 4_u);
        const auto& turn = lines[1];
        expect(turn["type"] == "turn");
        expect(turn["turnId"] == "turn-1");          // 分册 2 新字段
        const auto& msgs = turn["messages"];
        expect(msgs.size() == 4_u);                   // user + assistant + tool×2
        expect(msgs[0]["role"] == "user");
        expect(msgs[0]["content"] == "帮我查一下");
        expect(msgs[1]["role"] == "assistant");
        expect(msgs[1]["content"] == "查询完成");
        expect(msgs[2]["role"] == "tool");
        expect(msgs[2]["content"] == "文件内容：hello");
        expect(msgs[3]["role"] == "tool");
        // 纯消息无装饰断言（W1 核心）：assistant content 不含 ✻/📋
        expect(msgs[1]["content"].get<std::string>().find("✻") == std::string::npos);
        expect(msgs[1]["content"].get<std::string>().find("📋") == std::string::npos);

        // event_log 明细：一行一工具（callId/name/ok/summary/seq 齐全）
        const auto& el1 = lines[2];
        expect(el1["type"] == "event_log");
        expect(el1["turnId"] == "turn-1");
        expect(el1["callId"] == "call_1");
        expect(el1["name"] == "read_file");
        expect(el1["ok"] == true);
        expect(el1["summary"] == "文件内容：hello");
        const auto& el2 = lines[3];
        expect(el2["callId"] == "call_2");
        expect(el2["seq"] > el1["seq"]);              // 总线 seq 保序
    };

    "W2 无活动文件：落库跳过不抛（回合不受影响）"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w2_"};
        CLFSessionFileCtx ctx;   // 未 beginSessionFile——无活动文件
        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                              [&ctx] { return ctx.getActiveSessionFile(); },
                              /*startThread=*/false);

        CLFAgentEvent finished = makeEvent(CLFEventType::TurnFinished);
        finished.m_turnId = "turn-1";
        finished.m_text = "内容";
        bus.publish(finished);
        // 不抛即过（warn 落日志）；同时 ToolFinished 累积状态应正常清空
        bus.drainAll();
expect(writer.pumpOnce() == 1_u);
    };

    "W3 手动模式缓冲：多事件泵一轮全处理不丢"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w3_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("t", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                              [&ctx] { return ctx.getActiveSessionFile(); },
                              /*startThread=*/false);

        for (int i = 0; i < 20; ++i) {   // 20 个回合
            CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
            s.m_turnId = "turn-" + std::to_string(i + 1);
            s.m_text = "问题" + std::to_string(i + 1);
            bus.publish(s);
            CLFAgentEvent f = makeEvent(CLFEventType::TurnFinished);
            f.m_turnId = s.m_turnId;
            f.m_text = "回答" + std::to_string(i + 1);
            bus.publish(f);
        }
        bus.drainAll();
expect(writer.pumpOnce() == 40_u);   // 全量处理不丢

        const auto lines = readLines(path);
        expect(lines.size() == 21_u);        // header + 20 turn
        expect(lines[1]["turnId"] == "turn-1");
        expect(lines[20]["turnId"] == "turn-20");
    };

    "W4 TodoUpdated 即时落库：快照行不等轮末"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w4_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("t", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                              [&ctx] { return ctx.getActiveSessionFile(); },
                              /*startThread=*/false);

        CLFAgentEvent todo = makeEvent(CLFEventType::TodoUpdated);
        todo.m_turnId = "turn-1";
        CLF::CLFCore::CLFTodoItem item;
        item.m_id = "1";
        item.m_content = "任务A";
        item.m_status = "in_progress";
        todo.m_todos = {item};
        bus.publish(todo);
        bus.drainAll();
        expect(writer.pumpOnce() == 1_u);

        const auto lines = readLines(path);
        expect(lines.size() == 2_u);         // header + todo_snapshot
        expect(lines[1]["type"] == "todo_snapshot");
        expect(lines[1]["todos"][0]["id"] == "1");
    };

    "W5 端到端：AgentLoop + 总线 + writer → 新会话落库全链路"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w5_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("端到端", "test-model", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        CLF::CLFCore::CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        auto http = std::make_shared<MiniHttp>();
        CLF::CLFCore::CLFAgentLoop agent(config, http);
        agent.setEventBus(&bus);
        agent.setHistoryDir(dir.string());

        agent.runTurn("你好");
        bus.drainAll();
        writer.pumpOnce();

        const auto lines = readLines(path);
        expect(lines.size() == 2_u);         // header + turn
        const auto& turn = lines[1];
        expect(turn["type"] == "turn");
        expect(!turn["turnId"].get<std::string>().empty());
        const auto& msgs = turn["messages"];
        expect(msgs.size() == 2_u);          // user + assistant
        expect(msgs[0]["role"] == "user");
        expect(msgs[0]["content"] == "你好");
        expect(msgs[1]["role"] == "assistant");
        // 装饰断言（✻ 不在落库内容）留待分册 2 块 1 文案迁移完成后启用
        expect(msgs[1]["content"].get<std::string>().find("好") != std::string::npos);
    };

    "W6 中断回合落库：user 输入 + 已执行工具痕迹（无 assistant）"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w6_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("中断回合", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        // TurnStarted → ToolFinished（已执行 1 个）→ Interrupted
        CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
        s.m_turnId = "turn-9";
        s.m_text = "帮我跑命令";
        bus.publish(s);
        CLFAgentEvent t = makeEvent(CLFEventType::ToolFinished);
        t.m_turnId = "turn-9";
        t.m_callId = "call_x";
        t.m_name = "execute_command";
        t.m_ok = true;
        t.m_summary = "部分输出";
        bus.publish(t);
        CLFAgentEvent i = makeEvent(CLFEventType::Interrupted);
        i.m_turnId = "turn-9";
        bus.publish(i);

        bus.drainAll();
        writer.pumpOnce();

        const auto lines = readLines(path);
        expect(lines.size() == 3_u);          // header + turn + event_log
        const auto& turn = lines[1];
        expect(turn["turnId"] == "turn-9");   // 中断轮不跳号（实机实抓回归钉）
        const auto& msgs = turn["messages"];
        // resume 400 修根（2026-10-14）：中断轮也带合成 assistant + tool_calls
        // 声明——协议闭合（否则恢复上下文 tool 结果孤悬被 API 拒绝）
        expect(msgs.size() == 3_u);           // user + 合成 assistant + tool
        expect(msgs[0]["role"] == "user");
        expect(msgs[0]["content"] == "帮我跑命令");
        expect(msgs[1]["role"] == "assistant");
        expect(msgs[1]["content"] == "");
        expect(msgs[1]["tool_calls"].size() == 1_u);
        expect(msgs[1]["tool_calls"][0]["id"] == "call_x");
        expect(msgs[1]["tool_calls"][0]["name"] == "execute_command");
        expect(msgs[2]["role"] == "tool");
        expect(msgs[2]["content"] == "部分输出");
        expect(lines[2]["type"] == "event_log");
        expect(lines[2]["callId"] == "call_x");

        // 下一回合正常（状态已清空——TurnStarted 重新累积）
        CLFAgentEvent s2 = makeEvent(CLFEventType::TurnStarted);
        s2.m_turnId = "turn-10";
        s2.m_text = "继续";
        bus.publish(s2);
        CLFAgentEvent f2 = makeEvent(CLFEventType::TurnFinished);
        f2.m_turnId = "turn-10";
        f2.m_text = "完成";
        bus.publish(f2);
        bus.drainAll();
        writer.pumpOnce();
        const auto lines2 = readLines(path);
        expect(lines2.size() == 4_u);         // + turn（无工具 → 无 event_log）
        expect(lines2[3]["turnId"] == "turn-10");
        expect(lines2[3]["messages"].size() == 2_u);  // 仅 user + assistant
    };

    "W7 S0 notices 落库：先通知后用户，subtype/taskId 保留；仅通知也写 turn 行"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w7_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("通知落库", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
        s.m_turnId = "turn-7";
        s.m_text = "用户问题";
        s.m_notices = {{"sub-aaaa1111", "通知一"}, {"sub-bbbb2222", "通知二"}};
        bus.publish(s);
        CLFAgentEvent f = makeEvent(CLFEventType::TurnFinished);
        f.m_turnId = "turn-7";
        f.m_text = "最终答复";
        bus.publish(f);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);

        auto lines = readLines(path);
        expect(lines.size() == 2_u);   // header + turn
        if (lines.size() >= 2_u) {
            const auto& msgs = lines[1]["messages"];
            expect(msgs.size() == 4_u);   // 通知×2 + user + assistant
            if (msgs.size() == 4_u) {
                expect(msgs[0]["role"] == "user");
                expect(msgs[0]["content"] == "通知一");
                expect(msgs[0]["subtype"] == "subagent-notice");
                expect(msgs[0]["taskId"] == "sub-aaaa1111");
                expect(msgs[1]["role"] == "user");
                expect(msgs[1]["content"] == "通知二");
                expect(msgs[1]["subtype"] == "subagent-notice");
                expect(msgs[1]["taskId"] == "sub-bbbb2222");
                expect(msgs[2]["role"] == "user");
                expect(msgs[2]["content"] == "用户问题");
                expect(!msgs[2].contains("subtype"));
                expect(!msgs[2].contains("taskId"));
                expect(msgs[3]["role"] == "assistant");
                expect(msgs[3]["content"] == "最终答复");
            }
        }

        // 仅通知、无 user 文本、无 assistant：notices 非空即写（即使其余为空）
        CLFAgentEvent s2 = makeEvent(CLFEventType::TurnStarted);
        s2.m_turnId = "turn-8";
        s2.m_text = "";
        s2.m_notices = {{"sub-cccc3333", "仅通知"}};
        bus.publish(s2);
        CLFAgentEvent f2 = makeEvent(CLFEventType::TurnFinished);
        f2.m_turnId = "turn-8";
        f2.m_text = "";
        bus.publish(f2);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        lines = readLines(path);
        expect(lines.size() == 3_u);   // header + 两 turn 行
        if (lines.size() == 3_u) {
            const auto& msgs = lines[2]["messages"];
            expect(msgs.size() == 1_u);
            if (msgs.size() == 1_u) {
                expect(msgs[0]["role"] == "user");
                expect(msgs[0]["content"] == "仅通知");
                expect(msgs[0]["subtype"] == "subagent-notice");
                expect(msgs[0]["taskId"] == "sub-cccc3333");
            }
        }
    };

    "W8 S0 未提交 Interrupted 不写 turn 行；下一回合不带旧输入/旧工具，已提交仍写入"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w8_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("未提交中断", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
        s.m_turnId = "turn-8";
        s.m_text = "摘要期被打断的输入";
        bus.publish(s);
        CLFAgentEvent i = makeEvent(CLFEventType::Interrupted);
        i.m_turnId = "turn-8";
        i.m_inputCommitted = false;
        bus.publish(i);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        expect(readLines(path).size() == 1_u);   // 只有 header：未提交不写

        CLFAgentEvent s2 = makeEvent(CLFEventType::TurnStarted);
        s2.m_turnId = "turn-9";
        s2.m_text = "继续";
        bus.publish(s2);
        CLFAgentEvent f2 = makeEvent(CLFEventType::TurnFinished);
        f2.m_turnId = "turn-9";
        f2.m_text = "好";
        bus.publish(f2);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        const auto lines = readLines(path);
        expect(lines.size() == 2_u);   // header + 新回合
        if (lines.size() == 2_u) {
            expect(lines[1]["turnId"] == "turn-9");
            const auto& msgs = lines[1]["messages"];
            expect(msgs.size() == 2_u);
            if (msgs.size() == 2_u) {
                expect(msgs[0]["content"] == "继续");
                expect(msgs[1]["content"] == "好");
            }
        }
    };

    "W9 S0 TurnFailed：错误回合落 turn 行（notices/user、无 assistant、无 event_log）"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w9_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("错误回合", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
        s.m_turnId = "turn-fail-1";
        s.m_text = "错误问题";
        s.m_notices = {{"sub-deadbeef", "失败通知"}};
        bus.publish(s);
        CLFAgentEvent failed = makeEvent(CLFEventType::TurnFailed);
        failed.m_turnId = "turn-fail-1";
        failed.m_errorText = "HTTP 500";
        bus.publish(failed);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);

        const auto lines = readLines(path);
        expect(lines.size() == 2_u);   // header + turn（无 event_log）
        if (lines.size() == 2_u) {
            expect(lines[1]["type"] == "turn");
            expect(lines[1]["turnId"] == "turn-fail-1");
            const auto& msgs = lines[1]["messages"];
            expect(msgs.size() == 2_u);   // notice + user
            if (msgs.size() == 2_u) {
                expect(msgs[0]["subtype"] == "subagent-notice");
                expect(msgs[0]["taskId"] == "sub-deadbeef");
                expect(msgs[1]["role"] == "user");
                expect(msgs[1]["content"] == "错误问题");
                bool hasAssistant = false;
                for (const auto& m : msgs) {
                    if (m.value("role", "") == "assistant") hasAssistant = true;
                }
                expect(!hasAssistant);
            }
        }
    };

    "W10 S0 TurnFailed 带工具后：协议闭合保留工具声明；下一回合清空不串旧工具"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w10_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("错误工具回合", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
        s.m_turnId = "turn-fail-2";
        s.m_text = "跑工具";
        bus.publish(s);
        CLFAgentEvent t = makeEvent(CLFEventType::ToolFinished);
        t.m_turnId = "turn-fail-2";
        t.m_callId = "call_fail";
        t.m_name = "read_file";
        t.m_ok = true;
        t.m_summary = "输出";
        t.m_arguments = "{}";
        bus.publish(t);
        CLFAgentEvent failed = makeEvent(CLFEventType::TurnFailed);
        failed.m_turnId = "turn-fail-2";
        failed.m_errorText = "boom";
        bus.publish(failed);
        bus.drainAll();
        expect(writer.pumpOnce() == 3_u);

        auto lines = readLines(path);
        expect(lines.size() == 3_u);   // header + turn + event_log
        if (lines.size() == 3_u) {
            const auto& msgs = lines[1]["messages"];
            expect(msgs.size() == 3_u);   // user + 合成 assistant(tool_calls) + tool
            if (msgs.size() == 3_u) {
                expect(msgs[0]["role"] == "user");
                expect(msgs[1]["role"] == "assistant");
                expect(msgs[1]["content"] == "");
                expect(msgs[1]["tool_calls"].size() == 1_u);
                expect(msgs[1]["tool_calls"][0]["id"] == "call_fail");
                expect(msgs[2]["role"] == "tool");
            }
            expect(lines[2]["type"] == "event_log");
            expect(lines[2]["callId"] == "call_fail");
        }

        CLFAgentEvent s2 = makeEvent(CLFEventType::TurnStarted);
        s2.m_turnId = "turn-ok-2";
        s2.m_text = "下一轮";
        bus.publish(s2);
        CLFAgentEvent f2 = makeEvent(CLFEventType::TurnFinished);
        f2.m_turnId = "turn-ok-2";
        f2.m_text = "好了";
        bus.publish(f2);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        lines = readLines(path);
        expect(lines.size() == 4_u);   // + turn（不应再生 event_log）
        if (lines.size() == 4_u) {
            expect(lines[3]["turnId"] == "turn-ok-2");
            const auto& msgs = lines[3]["messages"];
            expect(msgs.size() == 2_u);
            if (msgs.size() == 2_u) {
                expect(msgs[0]["content"] == "下一轮");
                expect(msgs[1]["content"] == "好了");
            }
        }
    };

    "W11 B jobNotices：subagent→job→user→assistant 落库；仅 job 空终态也写；uncommitted 清空不串下一轮"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_writer_w11_"};
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("后台通知落库", "m", {});

        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus,
                                [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);
        // turn-1: sub + job + user + assistant
        CLFAgentEvent s = makeEvent(CLFEventType::TurnStarted);
        s.m_turnId = "turn-bg-1";
        s.m_text = "问题";
        s.m_notices = {{"sub-aaaaaaaa", "sub-text"}};
        s.m_jobNotices = {{"job-11111111", "job-text"}};
        bus.publish(s);
        CLFAgentEvent f = makeEvent(CLFEventType::TurnFinished);
        f.m_turnId = "turn-bg-1";
        f.m_text = "回答";
        bus.publish(f);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        auto lines = readLines(path);
        expect(lines.size() == 2_u);
        if (lines.size() == 2_u) {
            const auto& msgs = lines[1]["messages"];
            expect(msgs.size() == 4_u);
            if (msgs.size() == 4_u) {
                expect(msgs[0]["subtype"] == "subagent-notice");
                expect(msgs[0]["taskId"] == "sub-aaaaaaaa");
                expect(msgs[1]["role"] == "user");
                expect(msgs[1]["content"] == "job-text");
                expect(msgs[1]["subtype"] == "background-job-notice");
                expect(msgs[1]["taskId"] == "job-11111111");
                expect(msgs[2]["role"] == "user");
                expect(msgs[2]["content"] == "问题");
                expect(msgs[3]["role"] == "assistant");
                expect(msgs[3]["content"] == "回答");
            }
        }
        // turn-2: 仅 job notice、空 TurnFinished → messages 非空 → 必须写
        CLFAgentEvent s2 = makeEvent(CLFEventType::TurnStarted);
        s2.m_turnId = "turn-bg-2";
        s2.m_text = "";
        s2.m_jobNotices = {{"job-22222222", "only-job"}};
        bus.publish(s2);
        CLFAgentEvent f2 = makeEvent(CLFEventType::TurnFinished);
        f2.m_turnId = "turn-bg-2";
        f2.m_text = "";
        bus.publish(f2);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        lines = readLines(path);
        expect(lines.size() == 3_u);
        if (lines.size() == 3_u) {
            const auto& msgs = lines[2]["messages"];
            expect(msgs.size() == 1_u);
            if (msgs.size() == 1_u) {
                expect(msgs[0]["subtype"] == "background-job-notice");
                expect(msgs[0]["taskId"] == "job-22222222");
                expect(msgs[0]["content"] == "only-job");
            }
        }
        // turn-3: uncommitted Interrupted 带 job notices → 不写，清理
        CLFAgentEvent s3 = makeEvent(CLFEventType::TurnStarted);
        s3.m_turnId = "turn-bg-3";
        s3.m_text = "被打断";
        s3.m_jobNotices = {{"job-33333333", "should-not-land"}};
        bus.publish(s3);
        CLFAgentEvent i3 = makeEvent(CLFEventType::Interrupted);
        i3.m_turnId = "turn-bg-3";
        i3.m_inputCommitted = false;
        bus.publish(i3);
        bus.drainAll();
        writer.pumpOnce();
        expect(readLines(path).size() == 3_u);
        // turn-4: 普通回合，不带旧 job notice
        CLFAgentEvent s4 = makeEvent(CLFEventType::TurnStarted);
        s4.m_turnId = "turn-bg-4";
        s4.m_text = "继续";
        bus.publish(s4);
        CLFAgentEvent f4 = makeEvent(CLFEventType::TurnFinished);
        f4.m_turnId = "turn-bg-4";
        f4.m_text = "好";
        bus.publish(f4);
        bus.drainAll();
        expect(writer.pumpOnce() == 2_u);
        lines = readLines(path);
        expect(lines.size() == 4_u);
        if (lines.size() == 4_u) {
            const auto& msgs = lines[3]["messages"];
            expect(msgs.size() == 2_u);
            if (msgs.size() == 2_u) {
                expect(msgs[0]["content"] == "继续");
                expect(msgs[1]["content"] == "好");
            }
        }
    };
};

int main() {}
