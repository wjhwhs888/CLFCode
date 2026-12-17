// qa_CLFAgentLoop.cpp — Agent 主循环集成测试（L2，Mock HTTP）
// 覆盖：tool-calling 循环、安全策略阻断、流式累积

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <stdexcept>
#include <thread>

#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFTUI/CLFTerminalEventAdapter.hpp"   // 分册 4：渲染切轨装配
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFNetwork/CLFHttpClient.hpp"
#include "CLFTUI/CLFTerminalEventAdapter.hpp"  // 分册 2 块 1：装饰渲染断言迁移
#include "CLFTypes/CLFEventBus.hpp"

using namespace boost::ut;
using CLF::CLFCore::CLFAgentLoop;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFImageRef;
using CLF::CLFCore::CLFMessageCodec;
using CLF::CLFCore::CLFSessionManager;
using CLF::CLFCore::CLFTodoItem;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFSecurityMode;
using CLF::CLFNetwork::ICLFHttpClient;
using CLF::CLFNetwork::CLFHttpResponse;

namespace {

// Mock HTTP 客户端：按序消费预设响应
class MockHttpClient : public ICLFHttpClient {
public:
    void setTimeout(int) override {}
    // W5 修复（2026-09-23 批C-4）+ W1 修根（实机验收实抓）：与真实
    // CLFHttpClient 同语义——abort 只对"在途请求"置位（无在途时 no-op，
    // 防残留误伤下一回合首个请求）；流式循环中检查（"abort 在请求进行中"时序）
    void abort() override {
        if (m_inFlight) m_aborted = true;
    }

    // 预设同步响应（顺序消费）
    void pushResponse(const std::string& body, const std::string& error = "") {
        m_syncResponses.push_back({200, body, error});
    }

    // 预设流式响应（SSE 行序列，含 data: 前缀）
    void pushStream(const std::vector<std::string>& sseLines) {
        m_streamResponses.push_back(sseLines);
    }

    int syncCallCount() const { return m_syncCalls; }
    int streamCallCount() const { return m_streamCalls; }

    CLFHttpResponse postJson(const std::string&, const std::string& body) override {
        m_aborted = false;   // W1 修根对齐：入口无条件重置
        struct InFlightGuard { std::atomic<bool>& f;
                               ~InFlightGuard() { f.store(false); } } inFlight{m_inFlight};
        m_inFlight.store(true);
        ++m_syncCalls;
        lastBodies.push_back(body);  // T10d 不污染上下文断言
        // 预设不足必须抛异常，不能只 expect 后继续：boost::ut 的 expect 只记录
        // 失败、不终止执行，继续对空 deque 调 front()/pop_front() 是 UB——
        // MSVC Debug 的 _STL_VERIFY 会弹断言对话框，无人值守下进程永久挂起
        // （表现为 ctest 超时且无任何输出）。抛异常则由 runTurn 的 catch 兜住。
        if (m_syncResponses.empty()) {
            expect(false) << "MockHttpClient: sync response queue exhausted";
            throw std::runtime_error("MockHttpClient: sync response queue exhausted");
        }
        auto resp = m_syncResponses.front();
        m_syncResponses.pop_front();
        return resp;
    }

    CLFHttpResponse postJsonStream(
        const std::string&, const std::string& body,
        std::function<void(const std::string&)> onLine) override {
        m_aborted = false;   // W1 修根对齐：入口无条件重置
        struct InFlightGuard { std::atomic<bool>& f;
                               ~InFlightGuard() { f.store(false); } } inFlight{m_inFlight};
        m_inFlight.store(true);
        ++m_streamCalls;
        lastBodies.push_back(body);  // T10d 不污染上下文断言
        if (m_streamResponses.empty()) {  // 同 postJson：空队列 front() 是 UB
            expect(false) << "MockHttpClient: stream response queue exhausted";
            throw std::runtime_error("MockHttpClient: stream response queue exhausted");
        }
        auto lines = m_streamResponses.front();
        m_streamResponses.pop_front();
        int idx = 0;
        for (const auto& line : lines) {
            // W5：请求进行中 abort → 停止喂行、返回 wasAborted
            if (m_aborted) {
                CLFHttpResponse resp;
                resp.m_wasAborted = true;
                return resp;
            }
            onLine(line);
            // T6a: 喂到 hookAfterLine 行后触发注入的中断回调
            if (idx == hookAfterLine && onLineHook) onLineHook();
            ++idx;
        }
        return {200, "", ""};
    }

    // 请求体记录（T10d 不污染上下文断言）
    std::vector<std::string> lastBodies;

    // T6a 中断注入钩子
    int hookAfterLine = -1;
    std::function<void()> onLineHook;

private:
    std::deque<CLFHttpResponse> m_syncResponses;
    std::deque<std::vector<std::string>> m_streamResponses;
    int m_syncCalls = 0;
    int m_streamCalls = 0;
    std::atomic<bool> m_aborted{false};   // W5：abort 做实（真实客户端同字段语义）
    std::atomic<bool> m_inFlight{false};  // W1 修根：abort 仅在在途请求时置位
};

// 构造带 Mock 的 Agent + 注册 echo 工具。
// 分册 4 渲染切轨装配：bus(false) 手动模式（qa 静态期纪律——无线程）+
// render 适配器；runTurn 点调用（agent.runTurn——内置 drainAll 后断言
// MockOutput 即渲染结果）；operator-> 转发其余成员
struct AgentHarness {
    std::unique_ptr<CLFAgentLoop> agent;
    // bus 不可拷贝/移动——unique_ptr 持有（AgentHarness 默认可移动）
    std::unique_ptr<CLF::CLFTypes::CLFEventBus> bus =
        std::make_unique<CLF::CLFTypes::CLFEventBus>(false);
    std::unique_ptr<CLF::CLFTUI::CLFTerminalEventAdapter> adapter;

    // 点调用：setOutput 重建 render 适配器（输出目标 = MockOutput）
    void setOutput(CLF::CLFTypes::ICLFOutput* out) {
        agent->setOutput(out);
        adapter = std::make_unique<CLF::CLFTUI::CLFTerminalEventAdapter>(
            bus.get(), out, nullptr, /*renderToOutput=*/true);
    }
    // 点调用：runTurn + drainAll（渲染落到 MockOutput 后返回）
    std::string runTurn(const std::string& input) {
        auto r = agent->runTurn(input);
        bus->drainAll();
        return r;
    }
    CLFAgentLoop* operator->() { return agent.get(); }
    CLFAgentLoop& operator*() { return *agent; }   // registerConcludeTool 等引用参数
};

// 分册 4：直接构造场景（自定义 config）的装配——接管所有权
AgentHarness harnessFrom(std::unique_ptr<CLFAgentLoop> a) {
    AgentHarness h;
    h.agent = std::move(a);
    h.agent->setEventBus(h.bus.get());   // 事件接线（渲染切轨——漏接则零事件）
    return h;
}

AgentHarness makeAgent(std::shared_ptr<MockHttpClient> mock,
                       const std::string& mode = "edit",
                       int maxIters = 8,
                       bool stream = false) {
    CLFAgentConfig config;
    config.m_apiKey    = "test-key";
    config.m_modelName = "test-model";
    config.m_stream    = stream;
    config.m_securityMode = mode;
    config.m_maxToolCallIterations = maxIters;

    AgentHarness h;
    h.agent = std::make_unique<CLFAgentLoop>(config, mock);

    CLFTool echoTool;
    echoTool.m_name = "echo";
    echoTool.m_description = "echo test";
    echoTool.m_parametersSchema = R"({"type":"object","properties":{"msg":{"type":"string"}},"required":["msg"]})";
    echoTool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
    echoTool.m_handler = [](const std::string& args) { return "Echo:" + args; };
    h.agent->registerTool(echoTool);
    h.agent->setEventBus(h.bus.get());   // 事件接线（渲染切轨——漏接则零事件）

    return h;
}

// T6: 记录输出调用的 Mock（中断消息计数 + StatusKind 序列）
class MockOutput : public CLF::CLFTypes::ICLFOutput {
public:
    std::vector<std::string> contents;
    std::vector<ICLFOutput::StatusKind> kinds;

    void emitContent(const std::string& t) override { contents.push_back(t); }
    void emitRaw(const std::string&) override {}
    void emitStyledLine(const std::string&, LineStyle) override {}
    void setStatus(const std::string&, int, int) override {}
    void setStatusTextOnly(const std::string&) override {}
    bool confirm(const std::string&) override { return false; }
    void onInterrupt(std::function<void()> cb) override { m_cb = std::move(cb); }
    void showProgress(const std::vector<std::string>&) override {}
    void finishProgress(const std::string&) override {}
    void emitError(const std::string&) override {}
    void appendThinking(const std::string&) override {}
    void clearThinking() override {}
    void setStatusKind(StatusKind k) override { kinds.push_back(k); }
    void showFoldedBlock(const std::string& summary,
                         const std::vector<std::string>& lines) override {
        foldedSummary = summary;
        foldedLines = lines;
    }
    std::string foldedSummary;
    std::vector<std::string> foldedLines;

    void fireInterrupt() { if (m_cb) m_cb(); }
    int interruptEmissions() const {
        int n = 0;
        for (const auto& c : contents)
            if (c.find("已中断") != std::string::npos) ++n;
        return n;
    }

private:
    std::function<void()> m_cb;
};

// V 系列（J3，jsonl 会话文件上下文，2026-09-02）：临时目录 + mock + agent 组合
struct VSetup {
    CLFTest::CLFTestTempDir dir{"clf_agent_v_"};   // RAII 统一设施：析构自动清理（含重试 + 哨兵登记）
    std::shared_ptr<MockHttpClient> mock;
    AgentHarness agent;   // 分册 4：wrapper（runTurn 内置 drainAll）

    VSetup() {
        mock = std::make_shared<MockHttpClient>();
        agent = makeAgent(mock);
        agent->setHistoryDir(dir.string());   // temp 路径无中文，string() 安全
    }
    void pushStop(const std::string& content = "回答") {
        const std::string body =
            "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\""
            + content + "\"},\"finish_reason\":\"stop\"}]}";
        mock->pushResponse(body);
    }
    // 读 jsonl 全部行（nlohmann 对象列表）
    // ⚠️ 窄字符 ifstream 按 CP936 解释路径——中文文件名必须 u8path（编码陷阱族）
    static std::vector<nlohmann::json> readLines(const std::string& path) {
        std::vector<nlohmann::json> lines;
        std::ifstream f(std::filesystem::u8path(path));
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty()) continue;
            try { lines.push_back(nlohmann::json::parse(line)); } catch (...) {}
        }
        return lines;
    }
};

// A5（2026-09-02）：注册 concludesTurn 工具（静态声明回合结束）
void registerConcludeTool(CLFAgentLoop& agent) {
    CLFTool t;
    t.m_name = "finish_here";
    t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
    t.m_concludesTurn = true;
    t.m_handler = [](const std::string&) { return "turn finished"; };
    agent.registerTool(t);
}

// A5：生成单工具 tool_calls 响应体（content 传完整 JSON 值，如 "null" 或 "\"文本\""）
std::string toolCallBody(const std::string& name, const std::string& id,
                         const std::string& content = "null",
                         const std::string& finish = "tool_calls") {
    return R"({"choices":[{"message":{"role":"assistant","content":)" + content
         + R"(,"tool_calls":[{"id":")" + id
         + R"(","type":"function","function":{"name":")" + name
         + R"(","arguments":"{}"}}]},"finish_reason":")" + finish + R"("}]})";
}

// A5：生成无工具纯文本响应体
std::string stopBody(const std::string& content, const std::string& finish = "stop") {
    return R"({"choices":[{"message":{"role":"assistant","content":")"
         + content + R"("},"finish_reason":")" + finish + R"("}]})";
}

struct RecordingImageObserver : CLF::CLFCore::ICLFImageDeliveryObserver {
    struct Delivered {
        CLF::CLFCore::CLFImageDeliveryManifest m_manifest;
        std::uint64_t m_responseId = 0;
    };
    std::vector<Delivered> delivered;
    std::vector<std::uint64_t> finished;
    std::vector<CLF::CLFCore::CLFImageTurnEndReason> ended;

    void onImagesDelivered(const CLF::CLFCore::CLFImageDeliveryManifest& manifest,
                           std::uint64_t responseId) override {
        delivered.push_back({manifest, responseId});
    }
    void onResponseFinished(std::uint64_t responseId) override {
        finished.push_back(responseId);
    }
    void onTurnEnded(CLF::CLFCore::CLFImageTurnEndReason reason) override {
        ended.push_back(reason);
    }
};

} // anonymous namespace

const boost::ut::suite<"CLFAgentLoop"> tests = [] {
    "tool-calling 循环：先 tool_calls 后 stop，两轮完成"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(R"({
            "choices": [{
                "message": {
                    "role": "assistant",
                    "content": "让我查一下",
                    "tool_calls": [{
                        "id": "call_1",
                        "type": "function",
                        "function": {"name": "echo", "arguments": "{\"msg\":\"hi\"}"}
                    }]
                },
                "finish_reason": "tool_calls"
            }]
        })");
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "查询完成：Echo:{\"msg\":\"hi\"}"},
                "finish_reason": "stop"
            }]
        })");

        auto agent = makeAgent(mock);
        std::string result = agent.runTurn("echo hi");
        expect(mock->syncCallCount() == 2);
        expect(result.find("查询完成") != std::string::npos);
    };

    "Analyze 模式：命令类工具被阻断（不执行 handler）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        // 只有一轮响应：模型请求写工具 → 被阻断 → 结果回传 → 模型回复
        mock->pushResponse(R"({
            "choices": [{
                "message": {
                    "role": "assistant",
                    "content": null,
                    "tool_calls": [{
                        "id": "call_2",
                        "type": "function",
                        "function": {"name": "write_file", "arguments": "{\"path\":\"a.txt\"}"}
                    }]
                },
                "finish_reason": "tool_calls"
            }]
        })");
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "工具被安全策略阻断"},
                "finish_reason": "stop"
            }]
        })");

        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_securityMode = "analyze";
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));

        // 注册写工具（handler 不应被调用）
        bool handlerCalled = false;
        CLFTool writeTool;
        writeTool.m_name = "write_file";
        writeTool.m_risk = CLF::CLFCore::CLFToolRisk::Write;
        writeTool.m_handler = [&](const std::string&) { handlerCalled = true; return "wrote"; };
        agent->registerTool(writeTool);

        std::string result = agent.runTurn("写文件");
        expect(!handlerCalled); // 阻断，handler 未执行
        expect(result.find("安全策略") != std::string::npos ||
               result.find("Blocked") != std::string::npos);
    };

    "流式路径：SSE 行累积出完整内容 + tool_calls"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        config.m_maxToolCallIterations = 4;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));

        CLFTool timeTool;
        timeTool.m_name = "get_time";
        timeTool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        timeTool.m_handler = [](const std::string&) { return "12:00"; };
        agent->registerTool(timeTool);

        // 流式：文本 → tool_calls delta → finish_reason → [DONE]
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"时间\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"content\":\"查询中\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_s\",\"function\":{\"name\":\"get_time\",\"arguments\":\"\"}}]}}]}",
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"{}\"}}]}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"tool_calls\"}]}",
            "data: [DONE]"
        });
        // 第二轮：最终回答
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"现在是12:00\"}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"stop\"}]}",
            "data: [DONE]"
        });

        std::string result = agent.runTurn("几点了");
        expect(mock->streamCallCount() == 2);
        expect(result.empty()); // 流式返回空串（已实时输出）
    };

    // ========== T6: emitInterrupted 三时点中断（F17 裁决：不加 once 语义，测试兜底） ==========

    "T6a 中断于流式中：恰好一条中断消息 + Warn"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);
        // 分册 2 块 1：⏹/Warn 迁适配器——render 版适配器断言（事件驱动渲染）
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);

        mock->hookAfterLine = 1;  // 第 2 行之后触发中断
        mock->onLineHook = [&] { out.fireInterrupt(); };
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"a\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"content\":\"b\"}}]}",
            "data: [DONE]"
        });

        std::string result = agent.runTurn("hi");
        bus.drainAll();   // 事件 → 适配器渲染 → MockOutput
        expect(result == "[Interrupted]");
        expect(out.interruptEmissions() == 1);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    "T6b 中断于重试等待中：恰好一条中断消息 + Warn"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        config.m_maxToolCallIterations = 4;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);
        // 分册 2 块 1：⏹/Warn 迁适配器——render 版适配器断言
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);

        mock->pushResponse("", "timeout");  // 非致命 → 进入可中断重试等待

        std::string result;
        std::thread runner([&] { result = agent.runTurn("hi"); });
        std::this_thread::sleep_for(std::chrono::milliseconds(150));  // 已进入等待循环
        out.fireInterrupt();
        runner.join();
        bus.drainAll();   // 事件 → 适配器渲染 → MockOutput

        expect(result == "[Interrupted]");
        expect(out.interruptEmissions() == 1);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    // ========== W5: HTTP 中断语义（批C-4，2026-09-23） ==========

    "W5a abort 先于请求开始：no-op——请求正常发出（实机 bug 回归钉）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        // 无在途请求时 abort（= 工具执行期间按 ESC 的 HTTP 层动作）——
        // W1 修根（2026-09-23 实机实抓）：不得残留为"待决中断"误伤新回合
        // 首个请求（实机现象：中断后新回合模型零输出直接 ⏹ 已中断）
        mock->abort();
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}",
            "data: [DONE]"
        });

        std::string result = agent.runTurn("hi");
        expect(result != "[Interrupted]");
        expect(mock->streamCallCount() == 1);   // 请求正常发出
        expect(out.interruptEmissions() == 0);  // 零中断收尾
    };

    "W5b abort 在请求进行中：流式中途停止喂行，中断收尾"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);
        // 分册 2 块 1：⏹ 迁适配器——render 版适配器断言
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);

        mock->hookAfterLine = 1;  // 第 2 行之后触发 abort（仅 HTTP 层）
        mock->onLineHook = [&] { mock->abort(); };
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"a\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"content\":\"b\"}}]}",
            "data: [DONE]"
        });

        std::string result = agent.runTurn("hi");
        bus.drainAll();   // 事件 → 适配器渲染 → MockOutput
        expect(result == "[Interrupted]");
        expect(mock->streamCallCount() == 1);
        expect(out.interruptEmissions() == 1);
    };

    // ========== SW: 模型自发结束标记（2026-09-23 用户拍板双保险） ==========

    "SW1 模型自发 ✻ Worked（流式）：截断其后追问 + 丢弃 tool_calls + 不重复拼接"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        // 实机现象复刻：正文 → 自发 ✻ Worked → "用户"标签的模拟追问 →
        // 声明工具调用（模型"自己发指令自己执行"）
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"表格结果\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"content\":\"\\n✻ Worked for 3s\\n用户\\n列出所有 .md\"}}]}",
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_x\",\"function\":{\"name\":\"echo\",\"arguments\":\"\"}}]}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"tool_calls\"}]}",
            "data: [DONE]"
        });

        std::string result = agent.runTurn("列 json");
        expect(result != "[Interrupted]");
        expect(mock->streamCallCount() == 1);   // 工具零执行——无第二轮请求

        // 最终 assistant 消息：保留标记行、截断其后追问、worked 仅一次
        std::string lastAssistant;
        for (const auto& m : agent->getContext().getMessages())
            if (m.m_role == "assistant") lastAssistant = m.m_content;
        expect(lastAssistant.find("✻ Worked for 3s") != std::string::npos);
        expect(lastAssistant.find("列出所有") == std::string::npos);
        size_t count = 0, p = 0;
        while ((p = lastAssistant.find("✻ Worked", p)) != std::string::npos) {
            ++count;
            ++p;
        }
        expect(count == 1_ul);   // 不重复拼接真 Worked（尊重宣告）
    };

    "SW2 模型自发 ✻ Worked（同步）：同款截断与丢弃"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant",
                    "content": "结果如下\n✻ Worked for 5s\n用户\n再查一下别的",
                    "tool_calls": [{"id": "call_y", "type": "function",
                        "function": {"name": "echo", "arguments": "{}"}}]},
                "finish_reason": "tool_calls"
            }]
        })");

        std::string result = agent.runTurn("hi");
        expect(mock->syncCallCount() == 1);   // 工具零执行

        std::string lastAssistant;
        for (const auto& m : agent->getContext().getMessages())
            if (m.m_role == "assistant") lastAssistant = m.m_content;
        expect(lastAssistant.find("✻ Worked for 5s") != std::string::npos);
        expect(lastAssistant.find("再查一下别的") == std::string::npos);
    };

    // ========== T4: 状态点状态机（P1-1 接线全表） ==========

    "T4a 正常完成：Running → Done 序列，Done 常亮不自动清"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }]
        })");

        std::string result = agent.runTurn("hello");
        expect(!result.empty());
        expect(out.kinds.size() >= 2);
        expect(out.kinds.front() == CLF::CLFTypes::ICLFOutput::StatusKind::Running);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Done);
        // F14: turn 结束后 Done 常亮（无自动清除）
    };

    "T4b 致命错误 return：Error 不被 TurnGuard 覆盖（F20）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        mock->pushResponse("", "HTTP 401 unauthorized");

        std::string result = agent.runTurn("hi");
        expect(result.find("[Error]") != std::string::npos);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Error);
    };

    "T10a 同步响应 usage → 会话累计"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 90, "completion_tokens": 60, "total_tokens": 150}
        })");

        agent.runTurn("hello");
        expect(agent->getTotalTokensUsed() == 150);
    };

    "T10c 流式 usage chunk（choices 空数组）穿透 lambda → 会话累计"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));

        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"stop\"}]}",
            // 真实形态：usage chunk 的 choices 为空数组——必须穿透 lambda 的 choices 过滤
            "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":70,\"completion_tokens\":30,\"total_tokens\":100}}",
            "data: [DONE]"
        });

        agent.runTurn("hello");
        expect(agent->getTotalTokensUsed() == 100);
    };

    "T10d 会话缓存命中率 100%（流式 usage chunk）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock, "edit", 8, /*stream=*/true);
        agent.setOutput(&out);

        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"stop\"}]}",
            "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":90,\"completion_tokens\":10,"
                "\"total_tokens\":100,\"prompt_cache_hit_tokens\":90}}",
            "data: [DONE]"
        });

        agent.runTurn("hello");
        expect(agent->getSessionUsage().percentText() == "100");
    };

    "T10d 缓存命中 floor 防虚报（hit=prompt-1）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 90, "completion_tokens": 10, "total_tokens": 100,
                      "prompt_cache_hit_tokens": 89}
        })");

        agent.runTurn("hello");
        expect(agent->getSessionUsage().percentText() == "98");  // 89*100/90=98.88 → floor 98
    };

    "T10d 真实零命中显示 0%"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 90, "completion_tokens": 10, "total_tokens": 100,
                      "prompt_cache_hit_tokens": 0}
        })");

        agent.runTurn("hello");
        expect(agent->getSessionUsage().percentText() == "0");
    };

    "T10d 无 usage 不显示（流式）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock, "edit", 8, /*stream=*/true);
        agent.setOutput(&out);

        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"stop\"}]}",
            "data: [DONE]"
        });

        agent.runTurn("hello");
        expect(agent->getSessionUsage().percentText().empty());
    };

    "T10d 第三方 provider（usage 有但无缓存字段）不显示——区别于真实零命中"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);

        // 模拟 OpenAI 兼容第三方：usage 三字段齐全，但无任何缓存命中字段
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 90, "completion_tokens": 10, "total_tokens": 100}
        })");

        agent.runTurn("hello");
        // 无法统计 ≠ 零命中：不显示（不误导为 0%）
        expect(agent->getSessionUsage().percentText().empty());
    };

    "T10d 跨回合会话累计（工具循环两轮 Σ）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "",
                            "tool_calls": [{"id":"c1","type":"function",
                                "function":{"name":"echo","arguments":"{\"msg\":\"a\"}"}}]},
                "finish_reason": "tool_calls"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110,
                      "prompt_cache_hit_tokens": 50}
        })");
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "done"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110,
                      "prompt_cache_hit_tokens": 100}
        })");

        agent.runTurn("hello");
        // Σ: prompt 200 / hit 150 → floor 75%
        expect(agent->getSessionUsage().percentText() == "75");
        // 2026-09-20：本轮 = 回合内两次 API usage 之和（110+110）
        expect(agent->getTotalTokensUsed() == 220);
        expect(agent->getLastTurnTokens() == 220);
    };

    "T10d 会话累计跨回合不清零 + 对话流无缓存文案"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);

        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "first"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 90, "completion_tokens": 10, "total_tokens": 100,
                      "prompt_cache_hit_tokens": 90}
        })");
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "second"},
                "finish_reason": "stop"
            }]
        })");

        std::string first = agent.runTurn("one");
        expect(agent->getSessionUsage().percentText() == "100");
        // 缓存文案不进对话流（底部常亮参数行架构保证）
        expect(first.find("缓存命中") == std::string::npos);

        std::string second = agent.runTurn("two");
        expect(second.find("second") != std::string::npos);
        // 第二轮无 usage → 会话累计保持第一轮值（不清零）
        expect(agent->getSessionUsage().percentText() == "100");
        // 2026-09-20：第二轮无 usage → 本轮 = 0（快照清零语义），累计保持 100
        expect(agent->getTotalTokensUsed() == 100);
        expect(agent->getLastTurnTokens() == 0);
        // 请求 body 不含缓存文案（不污染上下文）
        expect(mock->lastBodies.size() >= 2);
        expect(mock->lastBodies[1].find("缓存命中") == std::string::npos);
    };

    "T10d 触顶回合：主循环累计、wrapUp 不计入"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        MockOutput out;
        auto agent = makeAgent(mock, "edit", /*maxIters=*/2);
        agent.setOutput(&out);

        // iter1/iter2 均返回 tool_calls → 循环耗尽触顶（wrapUp 不计入累计）
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "",
                            "tool_calls": [{"id":"c1","type":"function",
                                "function":{"name":"echo","arguments":"{\"msg\":\"a\"}"}}]},
                "finish_reason": "tool_calls"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110,
                      "prompt_cache_hit_tokens": 50}
        })");
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "",
                            "tool_calls": [{"id":"c2","type":"function",
                                "function":{"name":"echo","arguments":"{\"msg\":\"b\"}"}}]},
                "finish_reason": "tool_calls"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110,
                      "prompt_cache_hit_tokens": 100}
        })");
        // 触顶 wrapUp 同步请求响应（usage 不计入）
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "wrapped"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 500, "completion_tokens": 10, "total_tokens": 510,
                      "prompt_cache_hit_tokens": 500}
        })");

        std::string result = agent.runTurn("hello");
        expect(result.find("wrapped") != std::string::npos);
        // 会话累计 = 主循环两轮 Σ：prompt 200 / hit 150 → 75%（wrapUp 未计入）
        expect(agent->getSessionUsage().percentText() == "75");
    };

    "T10b 中断于流式中：usage 未到达不累计（R3）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = true;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        mock->hookAfterLine = 0;  // 第 1 行后中断，usage chunk 不会到达
        mock->onLineHook = [&] { out.fireInterrupt(); };
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"content\":\"a\"}}]}",
            "data: [DONE]"
        });

        std::string result = agent.runTurn("hi");
        expect(result == "[Interrupted]");
        expect(agent->getTotalTokensUsed() == 0);  // 落定规则：中断不累计
        // T10d: 中断不累计缓存命中（R3 同规则）
        expect(agent->getSessionUsage().percentText().empty());
    };

    "T7 /resume 回显走折叠块：历史不进滚动区（P2-1）"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_restore_test_");

        std::vector<CLFMessage> messages;
        messages.push_back({"user", "hello"});
        messages.push_back({"assistant", "world"});
        std::string path = CLFSessionManager::save(messages, dir.string(), false);

        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);

        // 分册 2 块 3：回显走事件重放（restoreSession 只做数据层重建——签名无 outEcho）
        bool ok = agent->restoreSession(path);
        expect(ok);

        // 历史内容不进滚动区（回显由 History* 事件经适配器渲染折叠块——
        // 此处无适配器装配，MockOutput 零内容即证 core 不直灌）
        bool leaked = false;
        for (const auto& c : out.contents)
            if (c.find("hello") != std::string::npos
                || c.find("world") != std::string::npos)
                leaked = true;
        expect(!leaked);
        // History* 事件重放断言在 qa_CLFSessionReplayer 套件
    };

    "T6c 中断于工具执行中：恰好一条中断消息 + Warn"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_stream = false;
        MockOutput out;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        agent.setOutput(&out);
        // 分册 2 块 1：⏹/Warn 迁适配器——render 版适配器断言
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);

        CLFTool slowTool;
        slowTool.m_name = "slow_read";
        slowTool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        slowTool.m_handler = [](const std::string&) {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            return "done";
        };
        agent->registerTool(slowTool);

        mock->pushResponse(R"({
            "choices": [{
                "message": {
                    "role": "assistant",
                    "content": null,
                    "tool_calls": [{
                        "id": "c1",
                        "type": "function",
                        "function": {"name": "slow_read", "arguments": "{}"}
                    }]
                },
                "finish_reason": "tool_calls"
            }]
        })");

        std::string result;
        std::thread runner([&] { result = agent.runTurn("go"); });
        std::this_thread::sleep_for(std::chrono::milliseconds(150));  // handler 执行中
        out.fireInterrupt();
        runner.join();
        bus.drainAll();   // 事件 → 适配器渲染 → MockOutput

        expect(result == "[Interrupted]");
        expect(out.interruptEmissions() == 1);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    // ========== U 系列：m_todos 线程安全（2026-09-02，设计-任务清单UI显示 §3.9） ==========

    // 加锁前该测试在 MSVC 下为数据竞争（UB）：handler 工作线程写 ↔ 渲染线程读。
    // 加锁后 getTodos 锁内拷贝、setTodos 锁内替换，并发读写必须稳定不崩、快照完整
    "U1 getTodos/setTodos 并发读写不崩且快照完整"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        auto agent = makeAgent(mock);
        agent->setTodos({{"1", "任务1", "pending"}, {"2", "任务2", "in_progress"}});

        std::atomic<bool> stop{false};
        std::thread writer([&] {
            int i = 0;
            while (!stop.load()) {
                // 模拟 handler 的"取副本 → 改 → 整体写回"模式（CLFBuiltinTools update 路径）
                auto todos = agent->getTodos();
                if (!todos.empty()) todos[0].m_status = (++i % 2) ? "completed" : "pending";
                agent->setTodos(std::move(todos));
            }
        });

        // 模拟 UI 渲染线程读：每帧一次快照拷贝，必须始终完整（2 项，无半截状态）
        for (int i = 0; i < 20000; ++i) {
            const auto snapshot = agent->getTodos();
            expect(snapshot.size() == 2_ul);
            expect(snapshot[0].m_content == std::string("任务1"));
        }

        stop.store(true);
        writer.join();
    };

    // ========== V 系列：jsonl 会话文件上下文（J3，设计-会话追加式保存.jsonl §3.9，2026-09-02） ==========

    "V1 beginSessionFile 建文件 + appendTurnLine 差集与快照字段"_test = [] {
        VSetup s;
        std::string path = s.agent->beginSessionFile("帮我查看项目");
        expect(!path.empty());
        expect(std::filesystem::exists(std::filesystem::u8path(path)));

        // 第一轮：无 todo 操作 → turn 行无 todos 字段
        s.pushStop("第一答");
        s.agent.runTurn("第一问");
        expect(s.agent->appendTurnLine() == path);

        auto lines = VSetup::readLines(path);
        expect(lines.size() == 2_ul);                 // header + turn
        expect(lines[0]["type"] == std::string("header"));
        expect(lines[0]["title"] == std::string("帮我查看项目"));
        expect(lines[1]["type"] == std::string("turn"));
        expect(lines[1]["messages"].size() == 2_ul);  // user + assistant
        expect(!lines[1].contains("todos"));          // 未操作 todo → 无快照字段

        // 第二轮：markTodosDirty + setTodos → turn 行带 todos 快照；轮末 m_todoDirty 清除。
        // ⚠️ 清单须非全完成（1✓1○）——否则会意外触发 T6 收尾（complete 行 + 面板置位），
        // 干扰"turn 行快照字段"断言（T6 行为由 V2 专门覆盖）
        s.agent->setTodos({{"1", "任务1", "completed"}, {"2", "任务2", "pending"}});
        s.agent->markTodosDirty();
        s.pushStop("第二答");
        s.agent.runTurn("第二问");
        s.agent->appendTurnLine();

        lines = VSetup::readLines(path);
        expect(lines.size() == 3_ul);
        expect(lines[2]["todos"].size() == 2_ul);
        expect(lines[2]["todos"][0]["status"] == std::string("completed"));
        expect(lines[2]["todos"][1]["status"] == std::string("pending"));

        // m_todoDirty 已清除 → 第三轮（不碰 todo）无 todos 字段
        s.pushStop("第三答");
        s.agent.runTurn("第三问");
        s.agent->appendTurnLine();
        lines = VSetup::readLines(path);
        expect(!lines[3].contains("todos"));
    };

    "V2 T6 全完成收尾：complete 行 + emit 收尾行 + 面板置位"_test = [] {
        MockOutput out;   // 先于 VSetup 声明：逆序析构时 agent（s 成员）先死、out 后死
        VSetup s;
        s.agent.setOutput(&out);
        // 分册 2 块 1：📋 收尾行迁适配器——render 版适配器断言
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        s.agent->setEventBus(&bus);
        s.agent->beginSessionFile("任务会话");
        s.agent->setTodos({{"1", "任务A", "completed"}, {"2", "任务B", "completed"}});

        s.pushStop("总结");
        s.agent.runTurn("完成吧");
        s.agent->appendTurnLine();
        bus.drainAll();   // 事件 → 适配器渲染 → MockOutput

        expect(s.agent->isTodoPanelDone());   // 面板置位

        // 收尾行已 emit 到对话流（多行格式：标识行 + 每任务一行）
        bool found = false, foundLine2 = false;
        for (const auto& c : out.contents) {
            if (c.find("任务清单（全部完成）") != std::string::npos) found = true;
            if (c.find("\n  ✓ 任务A") != std::string::npos
                && c.find("\n  ✓ 任务B") != std::string::npos) foundLine2 = true;
        }
        expect(found);
        expect(foundLine2);   // 每任务一行（2026-09-02 实机验收调整）

        // 文件含 complete 行（在 turn 行之前——T6 在 runTurn 完成分支，appendTurnLine 在轮末）
        auto lines = VSetup::readLines(s.agent->getActiveSessionFile());
        bool hasComplete = false;
        for (const auto& l : lines)
            if (l.value("type", "") == "complete") hasComplete = true;
        expect(hasComplete);
    };

    "V2b 非全完成不触发收尾 + 中断残留补收尾"_test = [] {
        MockOutput out;   // 先于 VSetup 声明（析构顺序：agent 先、out 后）
        VSetup s;
        s.agent.setOutput(&out);
        s.agent->beginSessionFile("任务会话");
        s.agent->setTodos({{"1", "任务A", "completed"}, {"2", "任务B", "pending"}});

        s.pushStop("未完成");
        s.agent.runTurn("继续");
        s.agent->appendTurnLine();

        expect(!s.agent->isTodoPanelDone());   // 面板保留
        bool found = false;
        for (const auto& c : out.contents)
            if (c.find("任务清单（全部完成）") != std::string::npos) found = true;
        expect(!found);

        // 中断残留场景（§八 补丁 5）：清单变全✓但上一轮未收尾 → 本轮完成分支补收尾
        s.agent->setTodos({{"1", "任务A", "completed"}, {"2", "任务B", "completed"}});
        s.pushStop("再来");
        s.agent.runTurn("再聊一轮");
        s.agent->appendTurnLine();
        expect(s.agent->isTodoPanelDone());
    };

    "V3 appendTodoSnapshotNow 即时写快照行（不等轮末）"_test = [] {
        VSetup s;
        s.agent->beginSessionFile("快照会话");
        s.agent->setTodos({{"1", "任务", "in_progress"}});
        s.agent->markTodosDirty();
        s.agent->appendTodoSnapshotNow();

        auto lines = VSetup::readLines(s.agent->getActiveSessionFile());
        expect(lines.size() == 2_ul);   // header + todo_snapshot（无 turn 行——未轮末）
        expect(lines[1]["type"] == std::string("todo_snapshot"));
        expect(lines[1]["todos"].size() == 1_ul);
        expect(lines[1]["todos"][0]["status"] == std::string("in_progress"));
    };

    "V4 restoreSession .jsonl 分流：m_resumedFrom 置位 + 面板隐藏（2026-09-23 拍板）"_test = [] {
        // 造一个 jsonl 会话：最后快照非全完成（1 completed + 1 in_progress）
        CLFTest::CLFTestTempDir dir("clf_agent_v4_");
        std::string srcPath = dir.string() + "/2026-08-25_10-00-00_旧会话.jsonl";  // 纯字符串拼接（UTF-8 字节），避免 path 窄构造按 CP936 解码
        {
            std::ofstream f(std::filesystem::u8path(srcPath), std::ios::binary);
            f << CLFMessageCodec::serializeHeaderLine("旧会话", "t", "sid", "model") << "\n";
            std::vector<CLFMessage> turn{{"user", "问"}, {"assistant", "答"}};
            f << CLFMessageCodec::serializeTurnLine(turn, "ts-1") << "\n";
            std::vector<CLFTodoItem> todos{{"1", "任务1", "completed"},
                                           {"2", "任务2", "in_progress"}};
            f << CLFMessageCodec::serializeTodoSnapshot(todos, "ts-2") << "\n";
        }

        VSetup s;
        expect(s.agent->restoreSession(srcPath));
        expect(s.agent->getResumedFrom() == srcPath);   // 恢复即续写态
        // 2026-09-23 用户拍板（D8 重拍）：resume 无条件隐藏面板——中断时
        // 快照是陈旧状态（模型不逐项核对更新，显示误导）；模型第一次调
        // todo_write 时以新数据重现（create/update 清 done——现成机制）
        expect(s.agent->isTodoPanelDone());
        const auto todos = s.agent->getTodos();
        expect(todos.size() == 2_ul);
        expect(todos[0].m_status == std::string("completed"));
        expect(todos[1].m_status == std::string("in_progress"));

        // 全完成快照 → 同样隐藏（无条件）
        std::string donePath = dir.string() + "/2026-08-25_11-00-00_全完成.jsonl";
        {
            std::ofstream f(std::filesystem::u8path(donePath), std::ios::binary);
            f << CLFMessageCodec::serializeHeaderLine("全完成", "t", "sid", "model") << "\n";
            std::vector<CLFMessage> turn{{"user", "问"}, {"assistant", "答"}};
            f << CLFMessageCodec::serializeTurnLine(turn, "ts-1") << "\n";
            std::vector<CLFTodoItem> todos{{"1", "任务1", "completed"}};
            f << CLFMessageCodec::serializeTodoSnapshot(todos, "ts-2") << "\n";
        }
        VSetup s2;
        expect(s2.agent->restoreSession(donePath));
        expect(s2.agent->isTodoPanelDone());   // 全完成 → 不显示
    };

    "V5 beginSessionFile 续写复制：源文件冻结 + resumedFrom 清除"_test = [] {
        // 造源文件（header + turn 共 2 行）
        CLFTest::CLFTestTempDir dir("clf_agent_v5_");
        std::string srcPath = dir.string() + "/2026-08-25_09-00-00_源会话.jsonl";
        {
            std::ofstream f(std::filesystem::u8path(srcPath), std::ios::binary);
            f << CLFMessageCodec::serializeHeaderLine("源会话", "t", "sid", "model") << "\n";
            std::vector<CLFMessage> turn{{"user", "第一问"}, {"assistant", "第一答"}};
            f << CLFMessageCodec::serializeTurnLine(turn, "ts-1") << "\n";
        }

        VSetup s;
        s.agent->setResumedFrom(srcPath);   // 模拟 restoreSession 已置位
        std::string contPath = s.agent->beginSessionFile("继续做");

        expect(!contPath.empty());
        expect(contPath != srcPath);
        expect(contPath.find("续.jsonl") != std::string::npos);   // 续命名
        expect(s.agent->getResumedFrom().empty());                // 生命周期：创建后清除
        expect(s.agent->getActiveSessionFile() == contPath);

        // 续文件 = 源文件全部行原样复制（header 原样——session_id 延续）
        auto srcLines  = VSetup::readLines(srcPath);
        auto contLines = VSetup::readLines(contPath);
        expect(contLines.size() == srcLines.size());
        expect(contLines[0]["session_id"] == std::string("sid"));
        expect(contLines[1]["messages"].size() == 2_ul);

        // 源文件冻结不变（续写后的轮次只写续文件）
        s.pushStop("续答");
        s.agent.runTurn("续问");
        s.agent->appendTurnLine();
        expect(VSetup::readLines(srcPath).size() == 2_ul);       // 源文件仍 2 行
        expect(VSetup::readLines(contPath).size() == 3_ul);      // 续文件 +1 行
    };

    // ========== W 系列：S3 摘要与模型切换（2026-09-02） ==========

    "W1 shouldSummarize 阈值判定与开关控制"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();

        // 开关开 + 极小窗口 → remaining < 阈值 → true
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_contextCompression = true;
        config.m_maxContextWindow   = 100;
        config.m_autoSummaryThreshold = 4000;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));
        expect(agent->shouldSummarize());

        // 开关关 → 恒 false（阈值不生效）
        CLFAgentConfig config2;
        config2.m_apiKey = "k";
        config2.m_contextCompression = false;
        config2.m_maxContextWindow   = 100;
        auto agent2 = harnessFrom(std::make_unique<CLFAgentLoop>(config2, mock));
        expect(!agent2->shouldSummarize());

        // 开关开 + 超大窗口 → false
        CLFAgentConfig config3;
        config3.m_apiKey = "k";
        config3.m_contextCompression = true;
        config3.m_maxContextWindow   = 1048576;
        auto agent3 = harnessFrom(std::make_unique<CLFAgentLoop>(config3, mock));
        expect(!agent3->shouldSummarize());
    };

    "W2 setModelName 查表覆盖 max_tokens"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_modelMaxTokens = {{"deepseek-v4-pro", 65536}, {"other-model", 4096}};
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));

        agent->setModelName("deepseek-v4-pro");
        expect(agent->getConfig().m_modelName == std::string("deepseek-v4-pro"));
        expect(agent->getConfig().m_maxTokens == 65536);   // 查表覆盖

        agent->setModelName("other-model");
        expect(agent->getConfig().m_maxTokens == 4096);

        agent->setModelName("unknown-model");
        expect(agent->getConfig().m_modelName == std::string("unknown-model"));
        expect(agent->getConfig().m_maxTokens == 4096);    // 未命中保持当前值
    };

    "W3 compressContextNow 开关关返回提示"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        CLFAgentConfig config;
        config.m_apiKey = "k";
        config.m_contextCompression = false;
        auto agent = harnessFrom(std::make_unique<CLFAgentLoop>(config, mock));

        const std::string r = agent->compressContextNow();
        expect(r.find("已关闭") != std::string::npos);
    };

    // ========== A5 系列：concludesTurn / 触顶优雅收尾 / max-tokens（2026-09-02，
    // 设计-工具调用循环上限机制改造 §五） ==========

    "A5-1 concludesTurn：工具循环停止 + 模型仍有最终响应（Done）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("finish_here", "call_a"));
        mock->pushResponse(stopBody("已收到，回合结束"));

        MockOutput out;
        auto agent = makeAgent(mock);
        registerConcludeTool(*agent);
        agent.setOutput(&out);
        std::string result = agent.runTurn("go");

        expect(mock->syncCallCount() == 2);   // 工具轮 + 最终响应轮
        expect(result.find("已收到") != std::string::npos);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Done);
    };

    "A5-2 concluded 后模型再发工具调用：丢弃 + 收尾（Done）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("finish_here", "call_a"));
        mock->pushResponse(toolCallBody("echo", "call_b", "\"我再查一下\""));

        MockOutput out;
        auto agent = makeAgent(mock);
        registerConcludeTool(*agent);
        agent.setOutput(&out);
        std::string result = agent.runTurn("go");

        expect(mock->syncCallCount() == 2);   // 丢弃后无第 3 次请求（若执行了 echo 会 continue）
        expect(result.find("我再查一下") != std::string::npos);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Done);
    };

    "A5-3 触顶：收尾请求发出 + 总结返回 + 非 [Error] + Warn"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("echo", "call_1"));   // 两轮工具耗尽上限（2）
        mock->pushResponse(toolCallBody("echo", "call_2"));
        mock->pushResponse(stopBody("已完成 A-F，剩余 G-Z")); // 触顶收尾请求

        MockOutput out;
        auto agent = makeAgent(mock, "edit", 2);
        agent.setOutput(&out);
        // 分册 2 块 1：触顶提示文案迁适配器——render 版适配器断言
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);
        std::string result = agent.runTurn("大任务");
        bus.drainAll();

        expect(mock->syncCallCount() == 3);   // 2 工具轮 + 1 收尾请求
        expect(result.find("已完成 A-F") != std::string::npos);
        expect(result.find("[Error]") == std::string::npos);
        // finalContent 纯净（提示文案出返回——适配器渲染）
        expect(result.find("已达工具调用上限") == std::string::npos);
        bool hasNotice = false;
        for (const auto& c : out.contents)
            if (c.find("已达工具调用上限") != std::string::npos) hasNotice = true;
        expect(hasNotice);   // 适配器按 capReached 渲染
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    "A5-4 收尾请求失败（响应 error）：降级文案 + 不逸出 + Warn"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("echo", "call_1"));
        mock->pushResponse("", "network error");   // 收尾请求失败

        MockOutput out;
        auto agent = makeAgent(mock, "edit", 1);
        agent.setOutput(&out);
        // 分册 2 块 1：触顶提示文案迁适配器
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);
        std::string result = agent.runTurn("go");   // 不抛 = 独立 try/catch 兜住
        bus.drainAll();

        expect(result.find("已达工具调用上限") == std::string::npos);  // 出返回
        bool hasNotice = false;
        for (const auto& c : out.contents)
            if (c.find("已达工具调用上限") != std::string::npos) hasNotice = true;
        expect(hasNotice);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    "A5-5 max-tokens：完成分支 Warn（内容保留）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(stopBody("部分内容", "length"));

        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);
        std::string result = agent.runTurn("go");

        expect(result.find("部分内容") != std::string::npos);   // 保留不回滚
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    "A5-6 concluded 后模型只发工具调用且无文本：仅 worked 行收尾"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("finish_here", "call_a"));
        mock->pushResponse(toolCallBody("echo", "call_b"));

        MockOutput out;
        auto agent = makeAgent(mock);
        registerConcludeTool(*agent);
        agent.setOutput(&out);
        std::string result = agent.runTurn("go");

        expect(mock->syncCallCount() == 2);
        // 分册 2 块 1：✻ worked 行出 finalContent（适配器渲染）——concluded
        // 后无文本 → 结果为空串；worked 渲染断言在 qa_CLFTerminalEventAdapter
        expect(result.empty());
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Done);
    };

    "A5-7 max-tokens 且带 tool_calls：照常继续循环（Done 非 Warn）"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("echo", "call_1", "null", "length"));
        mock->pushResponse(stopBody("继续后完成"));

        MockOutput out;
        auto agent = makeAgent(mock);
        agent.setOutput(&out);
        std::string result = agent.runTurn("go");

        expect(mock->syncCallCount() == 2);   // 不强制收尾：执行工具继续
        expect(result.find("继续后完成") != std::string::npos);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Done);
    };

    "A5-8 并行多工具任一 concludesTurn：结束 + 最终响应"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        // 两个 tool_calls 并行：echo + finish_here（任一 true → 结束）
        const std::string body =
            R"({"choices":[{"message":{"role":"assistant","content":null,"tool_calls":[)"
            R"({"id":"call_1","type":"function","function":{"name":"echo","arguments":"{}"}},)"
            R"({"id":"call_2","type":"function","function":{"name":"finish_here","arguments":"{}"}})"
            R"(]},"finish_reason":"tool_calls"}]})";
        mock->pushResponse(body);
        mock->pushResponse(stopBody("两工具都执行，回合结束"));

        MockOutput out;
        auto agent = makeAgent(mock);
        registerConcludeTool(*agent);
        agent.setOutput(&out);
        std::string result = agent.runTurn("go");

        expect(mock->syncCallCount() == 2);
        expect(result.find("两工具都执行") != std::string::npos);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Done);
    };

    "A5-9 流式配置下触顶：收尾请求体非流式（防 parse_error.101 回归）"_test = [] {
        // 2026-09-02 实机 bug：m_stream=true 时收尾请求复用带 "stream":true 的
        // 请求体 → DeepSeek 返回 SSE 文本 → postJson 同步读回整串 "data: ..."
        // 解析失败。修复：收尾请求用 m_stream=false 的副本配置（协议匹配）
        auto mock = std::make_shared<MockHttpClient>();
        // 主循环两轮流式（SSE 行序列）
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c1\",\"function\":{\"name\":\"echo\",\"arguments\":\"\"}}]}}]}",
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"{}\"}}]}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"tool_calls\"}]}",
            "data: [DONE]"
        });
        mock->pushStream({
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c2\",\"function\":{\"name\":\"echo\",\"arguments\":\"\"}}]}}]}",
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"{}\"}}]}}]}",
            "data: {\"choices\":[{\"finish_reason\":\"tool_calls\"}]}",
            "data: [DONE]"
        });
        // 收尾请求走同步队列（非流式响应）
        mock->pushResponse(stopBody("已完成 A-F，剩余 G-Z"));

        MockOutput out;
        auto agent = makeAgent(mock, "edit", 2, /*stream=*/true);
        agent.setOutput(&out);
        // 分册 2 块 1：触顶提示文案迁适配器——render 版适配器断言
        CLF::CLFTypes::CLFEventBus bus(false);
        CLF::CLFCore::CLFTimerLabels labels;
        CLF::CLFTUI::CLFTerminalEventAdapter adapter(&bus, &out, &labels, true);
        agent->setEventBus(&bus);
        std::string result = agent.runTurn("大任务");
        bus.drainAll();

        expect(mock->streamCallCount() == 2);   // 主循环流式
        expect(mock->syncCallCount() == 1);     // 仅收尾请求同步
        expect(result.empty());                 // 流式模式返回空串（已实时 emit）
        bool hasSummary = false, hasNotice = false, hasParseError = false;
        for (const auto& c : out.contents) {
            if (c.find("已完成 A-F") != std::string::npos) hasSummary = true;
            if (c.find("已达工具调用上限") != std::string::npos) hasNotice = true;
            if (c.find("JSON parse failed") != std::string::npos) hasParseError = true;
        }
        expect(hasSummary);
        expect(hasNotice);
        expect(!hasParseError);
        expect(out.kinds.back() == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);
    };

    // ========== v2.4 §4.8 / M2：视觉能力判定与会话图片开关 ==========

    "A7 视觉能力：vision_models 精确匹配（大小写不敏感）+ flash 兜底"_test = [] {
        CLF::CLFCore::CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key";
        cfg.m_modelName = "deepseek-v4-flash";
        auto flash = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(flash->isVisionCapableModel());

        cfg.m_modelName = "DeepSeek-V4-Pro";
        auto pro = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(!pro->isVisionCapableModel());

        cfg.m_visionModels = {"deepseek-v4-pro"};
        auto listed = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(listed->isVisionCapableModel());
        cfg.m_visionModels = {"DEEPSEEK-V4-PRO"};
        auto ci = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(ci->isVisionCapableModel());

        cfg.m_modelName = "plain-text-model";
        cfg.m_visionModels.clear();
        auto plain = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(!plain->isVisionCapableModel());
    };

    "A8 会话图片开关：初始=config.image_input，set/is 使用 atomic（无数据竞争）"_test = [] {
        CLF::CLFCore::CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key";
        cfg.m_imageInput = true;
        auto on = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(on->isImageInputEnabled());
        on->setImageInputEnabled(false);
        expect(!on->isImageInputEnabled());
        on->setImageInputEnabled(true);
        expect(on->isImageInputEnabled());

        cfg.m_imageInput = false;
        auto off = std::make_shared<CLF::CLFCore::CLFAgentLoop>(cfg);
        expect(!off->isImageInputEnabled());

        // 并发读写 atomic 开关（压力用例；结果只要求不崩溃/读到 bool 值）
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                const bool v = off->isImageInputEnabled();
                (void)v;
            }
        });
        for (int i = 0; i < 2000; ++i) off->setImageInputEnabled((i & 1) == 0);
        stop.store(true, std::memory_order_relaxed);
        reader.join();
        off->setImageInputEnabled(false);
        expect(!off->isImageInputEnabled());
    };

    "P8/P9 图片错误 → 剥图重试一次；下回合重置后可再带图"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_agent_img_fallback_");
        const std::string imgPath = dir.string() + "/pic.png";
        {
            std::ofstream f(imgPath, std::ios::binary | std::ios::trunc);
            const std::string bytes = std::string("\x89PNG\r\n\x1a\n", 8) + "img";
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key";
        cfg.m_modelName = "deepseek-v4-flash";
        cfg.m_stream = false;
        cfg.m_securityMode = "auto";
        cfg.m_imageInput = true;
        cfg.m_maxToolCallIterations = 6;
        cfg.m_maxParallelToolCalls = 1;
        auto mock = std::make_shared<MockHttpClient>();
        auto loop = std::make_unique<CLFAgentLoop>(cfg, mock);
        CLFTool imgTool;
        imgTool.m_name = "read_file";
        imgTool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        imgTool.m_isRead = true;
        imgTool.m_handler = [imgPath](const std::string&) {
            nlohmann::json j;
            j["success"] = true;
            j["content"] = "[图片: " + imgPath + "]";
            j["images"] = nlohmann::json::array(
                {{{"path", imgPath}, {"mime", "image/png"}, {"size", 11}}});
            return j.dump();
        };
        loop->registerTool(imgTool);

        // iter1: tool_calls(read_file) → iter2: 请求带图但 HTTP 400 invalid image
        // → 剥图重建重试 iter3: 文本占位、无 image_url → stop 成功。
        mock->pushResponse(toolCallBody("read_file", "call_img"));
        mock->pushResponse("", "HTTP 400 invalid image payload");
        mock->pushResponse(stopBody("after strip"));
        const std::string out1 = loop->runTurn("看图");
        expect(out1 == std::string("after strip"));
        expect(mock->syncCallCount() == 3);
        expect(mock->lastBodies.size() == 3u);
        expect(mock->lastBodies[1].find("\"image_url\"") != std::string::npos);
        expect(mock->lastBodies[2].find("\"image_url\"") == std::string::npos);
        expect(mock->lastBodies[2].find("图片已省略") != std::string::npos);

        // 下一用户回合：m_imageFallbackUsed 重置，原工具图仍在 context，可再次带图。
        mock->pushResponse(stopBody("second ok"));
        const std::string out2 = loop->runTurn("继续");
        expect(out2 == std::string("second ok"));
        expect(mock->syncCallCount() == 4);
        expect(mock->lastBodies[3].find("\"image_url\"") != std::string::npos);
    };

    "S3-S6 CUA transient tag：交付 -> responseId -> onResponseFinished -> 一次性 spent 占位不重发"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_agent_cua_oneshot_");
        const std::string imgPath = dir.string() + "/cua.png";
        {
            std::ofstream f(imgPath, std::ios::binary | std::ios::trunc);
            const std::string bytes = std::string("\x89PNG\r\n\x1a\n", 8) + "cua";
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key";
        cfg.m_modelName = "deepseek-v4-flash";
        cfg.m_stream = false;
        cfg.m_securityMode = "auto";
        cfg.m_imageInput = true;
        cfg.m_maxToolCallIterations = 4;
        auto mock = std::make_shared<MockHttpClient>();
        auto loop = std::make_unique<CLFAgentLoop>(cfg, mock);

        CLF::CLFCore::CLFImageRef ref;
        ref.m_path = imgPath;
        ref.m_mimeType = "image/png";
        ref.m_sizeBytes = 11;
        ref.m_source = "tool:computer_screenshot";
        ref.m_cuaCaptureTag.m_generation = 7;
        ref.m_cuaCaptureTag.m_captureSeq = 11;
        CLFMessage injected;
        injected.m_role = "tool";
        injected.m_toolCallId = "call_cua";
        injected.m_name = "computer_screenshot";
        injected.m_content = "{\"status\":\"captured\"}";
        injected.m_images.push_back(ref);
        const_cast<CLF::CLFCore::CLFContext&>(loop->getContext()).appendMessage(injected);

        RecordingImageObserver observer;
        loop->setImageDeliveryObserver(&observer);
        mock->pushResponse(stopBody("first"));
        expect(loop->runTurn("look") == std::string("first"));
        expect(mock->syncCallCount() == 1);
        expect(mock->lastBodies[0].find("\"image_url\"") != std::string::npos);
        expect(observer.delivered.size() == 1u);
        expect(observer.delivered[0].m_responseId == 1u);
        expect(observer.delivered[0].m_manifest.m_items.size() == 1u);
        const auto& item = observer.delivered[0].m_manifest.m_items[0];
        expect(item.m_toolCallId == std::string("call_cua"));
        expect(item.m_captureTag.m_generation == 7u);
        expect(item.m_captureTag.m_captureSeq == 11u);
        expect(observer.finished.size() == 1u && observer.finished[0] == 1u);
        expect(observer.ended.size() == 1u &&
               observer.ended[0] == CLF::CLFCore::CLFImageTurnEndReason::Normal);

        // 第二次请求前经历 /vision off->on：同一 tag 已 spent，只输出文字占位，不重发。
        loop->setImageInputEnabled(false);
        loop->setImageInputEnabled(true);
        mock->pushResponse(stopBody("second"));
        expect(loop->runTurn("again") == std::string("second"));
        expect(mock->syncCallCount() == 2);
        expect(mock->lastBodies[1].find("\"image_url\"") == std::string::npos);
        expect(mock->lastBodies[1].find("图片已省略") != std::string::npos);
        expect(observer.delivered.size() == 1u);   // 无新交付
        expect(observer.finished.size() == 2u && observer.finished[1] == 2u);
        expect(observer.ended.size() == 2u &&
               observer.ended[1] == CLF::CLFCore::CLFImageTurnEndReason::Normal);
    };

    "S4 失败响应不交付：HTTP 致命错误无 onImagesDelivered，onTurnEnded(Error)"_test = [] {
        auto mock = std::make_shared<MockHttpClient>();
        auto h = makeAgent(mock);
        RecordingImageObserver observer;
        h->setImageDeliveryObserver(&observer);
        mock->pushResponse("", "HTTP 400 invalid prompt");
        const std::string out = h.runTurn("x");
        expect(out.find("[Error]") == 0u);
        expect(observer.delivered.empty());
        expect(observer.finished.empty());
        expect(observer.ended.size() == 1u &&
               observer.ended[0] == CLF::CLFCore::CLFImageTurnEndReason::Error);
    };

    "wrap-up：待交付 CUA 图只占位，普通 read_file 图仍按 rounds 保留；不回调交付"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_agent_wrapup_img_");
        const std::string cuaPath = dir.string() + "/cua.png";
        const std::string readPath = dir.string() + "/read.png";
        const std::string cuaBytes = std::string("\x89PNG\r\n\x1a\n", 8) + "CUAPAYLOAD";
        const std::string readBytes = std::string("\x89PNG\r\n\x1a\n", 8) + "READPAYLOAD";
        {
            std::ofstream f(cuaPath, std::ios::binary | std::ios::trunc);
            f.write(cuaBytes.data(), static_cast<std::streamsize>(cuaBytes.size()));
        }
        {
            std::ofstream f(readPath, std::ios::binary | std::ios::trunc);
            f.write(readBytes.data(), static_cast<std::streamsize>(readBytes.size()));
        }
        CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key";
        cfg.m_modelName = "deepseek-v4-flash";
        cfg.m_stream = false;
        cfg.m_securityMode = "auto";
        cfg.m_imageInput = true;
        cfg.m_maxToolCallIterations = 1;   // 一轮 tool_calls 后触发触顶 wrap-up
        auto mock = std::make_shared<MockHttpClient>();
        auto loop = std::make_unique<CLFAgentLoop>(cfg, mock);
        CLFTool echo;
        echo.m_name = "echo";
        echo.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        echo.m_handler = [](const std::string& args) { return "Echo:" + args; };
        loop->registerTool(echo);

        CLF::CLFCore::CLFContext& ctx =
            const_cast<CLF::CLFCore::CLFContext&>(loop->getContext());
        CLFMessage cuaMsg;
        cuaMsg.m_role = "tool";
        cuaMsg.m_toolCallId = "call_cua";
        cuaMsg.m_name = "computer_screenshot";
        cuaMsg.m_content = "{\"status\":\"captured\"}";
        CLFImageRef cuaRef;
        cuaRef.m_path = cuaPath;
        cuaRef.m_mimeType = "image/png";
        cuaRef.m_sizeBytes = cuaBytes.size();
        cuaRef.m_source = "tool:computer_screenshot";
        cuaRef.m_cuaCaptureTag.m_generation = 8;
        cuaRef.m_cuaCaptureTag.m_captureSeq = 3;
        cuaMsg.m_images.push_back(cuaRef);
        ctx.appendMessage(cuaMsg);
        CLFMessage readMsg;
        readMsg.m_role = "tool";
        readMsg.m_toolCallId = "call_read";
        readMsg.m_name = "read_file";
        readMsg.m_content = "{\"success\":true,\"content\":\"[图片: read]\"}";
        CLFImageRef readRef;
        readRef.m_path = readPath;
        readRef.m_mimeType = "image/png";
        readRef.m_sizeBytes = readBytes.size();
        readRef.m_source = "tool:read_file";
        readMsg.m_images.push_back(readRef);
        ctx.appendMessage(readMsg);

        RecordingImageObserver observer;
        loop->setImageDeliveryObserver(&observer);
        mock->pushResponse(toolCallBody("echo", "call_e"));
        mock->pushResponse(stopBody("wrapped"));
        (void)loop->runTurn("go");

        expect(mock->syncCallCount() == 2);
        expect(mock->lastBodies.size() == 2u);
        const std::string cuaB64 = CLF::CLFCore::CLFImageInput::encodeBase64(cuaBytes);
        const std::string readB64 = CLF::CLFCore::CLFImageInput::encodeBase64(readBytes);
        expect(mock->lastBodies[1].find(cuaB64) == std::string::npos);
        expect(mock->lastBodies[1].find(readB64) != std::string::npos);
        expect(mock->lastBodies[1].find("图片已省略") != std::string::npos);
        // 首次 tool_calls 响应是合法接受响应（manifest 含两图，交付一次）；
        // wrap-up 请求虽带 read_file 图但不产生第二次交付回调。
        expect(observer.delivered.size() == 1u);
        expect(observer.delivered[0].m_responseId == 1u);
        expect(observer.delivered[0].m_manifest.m_items.size() == 2u);
        expect(observer.finished.size() == 1u && observer.finished[0] == 1u);
        expect(observer.ended.size() == 1u &&
               observer.ended[0] == CLF::CLFCore::CLFImageTurnEndReason::WrapUp);
    };

    "已批准进度observer：真实AgentLoop同步两轮工具回合按检查点上报Starting/WaitingModel/ExecutingTool单工具0/1→1/1/…Finalizing；不改结果/轮次按真实模型轮递增；tokens未知"_test = [] {
        struct RecordingProgress final : CLF::CLFTypes::ICLFAgentProgressObserver {
            std::vector<CLF::CLFTypes::CLFActivityProgress> updates;
            void onAgentProgress(const CLF::CLFTypes::CLFAgentProgressUpdate& update) noexcept override {
                try { updates.push_back(update.m_progress); } catch (...) {}
            }
        };
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(toolCallBody("echo", "call_progress"));
        mock->pushResponse(stopBody("progress-final"));
        auto agent = makeAgent(mock);
        RecordingProgress rec;
        agent->setProgressObserver(&rec);
        const std::string result = agent.runTurn("go progress");
        expect(mock->syncCallCount() == 2);
        expect(result.find("progress-final") != std::string::npos);
        using P = CLF::CLFTypes::CLFActivityPhase;
        expect(rec.updates.size() == 6_ul);
        if (rec.updates.size() == 6_ul) {
            const auto& u = rec.updates;
            expect(u[0].m_phase == P::Starting && u[0].m_iteration == -1 && u[0].m_currentStep.empty());
            expect(u[1].m_phase == P::WaitingModel && u[1].m_iteration == 1 && u[1].m_currentStep.empty());
            expect(u[2].m_phase == P::ExecutingTool && u[2].m_iteration == 1);
            expect(u[2].m_currentStep == std::string("echo"));
            expect(u[2].m_completedSteps == 0 && u[2].m_totalSteps == 1);
            expect(u[3].m_phase == P::ExecutingTool && u[3].m_iteration == 1);
            expect(u[3].m_currentStep.empty());
            expect(u[3].m_completedSteps == 1 && u[3].m_totalSteps == 1);
            expect(u[4].m_phase == P::WaitingModel && u[4].m_iteration == 2);
            expect(u[4].m_currentStep.empty() && u[4].m_completedSteps == -1 && u[4].m_totalSteps == -1);
            expect(u[5].m_phase == P::Finalizing && u[5].m_iteration == 2 && u[5].m_currentStep.empty());
            for (std::size_t i = 0; i < u.size(); ++i) {
                expect(u[i].m_tokens == -1);
                expect(u[i].m_lastActivityAtMs >= 0);
                if (i > 0) expect(u[i].m_lastActivityAtMs >= u[i - 1].m_lastActivityAtMs);
            }
        }
        // 可选 setter：清空后同一 loop 不再上报，行为/结果仍成功。
        rec.updates.clear();
        agent->setProgressObserver(nullptr);
        mock->pushResponse(stopBody("no-observer-final"));
        const std::string r2 = agent.runTurn("again");
        expect(mock->syncCallCount() == 3);
        expect(r2.find("no-observer-final") != std::string::npos);
        expect(rec.updates.empty());
    };

    "已批准进度observer：一次模型响应2个工具调用→逐工具start/finish真实计数0/2→1/2→2/2，currentStep仅实际运行工具名"_test = [] {
        struct RecordingProgress final : CLF::CLFTypes::ICLFAgentProgressObserver {
            std::vector<CLF::CLFTypes::CLFActivityProgress> updates;
            void onAgentProgress(const CLF::CLFTypes::CLFAgentProgressUpdate& update) noexcept override {
                try { updates.push_back(update.m_progress); } catch (...) {}
            }
        };
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(R"({
            "choices": [{
                "message": {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [{
                        "id": "call_multi_1", "type": "function",
                        "function": {"name": "echo", "arguments": "{\"msg\":\"one\"}"}
                    }, {
                        "id": "call_multi_2", "type": "function",
                        "function": {"name": "echo", "arguments": "{\"msg\":\"two\"}"}
                    }]
                },
                "finish_reason": "tool_calls"
            }]
        })");
        mock->pushResponse(stopBody("multi-progress-final"));
        auto agent = makeAgent(mock);
        RecordingProgress rec;
        agent->setProgressObserver(&rec);
        const std::string result = agent.runTurn("go two tools");
        expect(mock->syncCallCount() == 2);
        expect(result.find("multi-progress-final") != std::string::npos);
        using P = CLF::CLFTypes::CLFActivityPhase;
        // 2个echo在makeAgent中未声明并发安全→Exclusive逐个run：每个实际start/finish都有观测。
        expect(rec.updates.size() == 8_ul);
        if (rec.updates.size() == 8_ul) {
            const auto& u = rec.updates;
            expect(u[0].m_phase == P::Starting);
            expect(u[1].m_phase == P::WaitingModel && u[1].m_iteration == 1);
            expect(u[2].m_phase == P::ExecutingTool && u[2].m_iteration == 1);
            expect(u[2].m_currentStep == std::string("echo"));
            expect(u[2].m_completedSteps == 0 && u[2].m_totalSteps == 2);
            expect(u[3].m_phase == P::ExecutingTool && u[3].m_iteration == 1);
            expect(u[3].m_currentStep.empty());   // 第一个已结束/第二个尚未start，不冒充当前步骤
            expect(u[3].m_completedSteps == 1 && u[3].m_totalSteps == 2);
            expect(u[4].m_phase == P::ExecutingTool && u[4].m_iteration == 1);
            expect(u[4].m_currentStep == std::string("echo"));
            expect(u[4].m_completedSteps == 1 && u[4].m_totalSteps == 2);
            expect(u[5].m_phase == P::ExecutingTool && u[5].m_iteration == 1);
            expect(u[5].m_currentStep.empty());
            expect(u[5].m_completedSteps == 2 && u[5].m_totalSteps == 2);
            expect(u[6].m_phase == P::WaitingModel && u[6].m_iteration == 2);
            expect(u[7].m_phase == P::Finalizing && u[7].m_iteration == 2);
            for (const auto& p : u) {
                expect(p.m_tokens == -1);
                expect(p.m_lastActivityAtMs >= 0);
            }
        }
    };

    "已批准进度observer：两个并发安全工具真实并行→start/finish回调串行观测completed非递减0..2、total2，峰值并行2"_test = [] {
        struct RecordingProgress final : CLF::CLFTypes::ICLFAgentProgressObserver {
            std::vector<CLF::CLFTypes::CLFActivityProgress> updates;
            void onAgentProgress(const CLF::CLFTypes::CLFAgentProgressUpdate& update) noexcept override {
                try { updates.push_back(update.m_progress); } catch (...) {}
            }
        };
        auto mock = std::make_shared<MockHttpClient>();
        mock->pushResponse(R"({
            "choices": [{
                "message": {"role":"assistant","content":"","tool_calls":[{
                    "id":"call_par_1","type":"function",
                    "function":{"name":"par_echo","arguments":"{\"msg\":\"one\"}"}
                },{
                    "id":"call_par_2","type":"function",
                    "function":{"name":"par_echo","arguments":"{\"msg\":\"two\"}"}
                }]},
                "finish_reason":"tool_calls"
            }]
        })");
        mock->pushResponse(stopBody("parallel-final"));
        CLFAgentConfig config;
        config.m_apiKey = "test-key"; config.m_modelName = "test-model";
        config.m_stream = false; config.m_securityMode = "edit";
        config.m_maxToolCallIterations = 8; config.m_maxParallelToolCalls = 2;
        AgentHarness h;
        h.agent = std::make_unique<CLFAgentLoop>(config, mock);
        std::atomic<int> active{0}, peak{0};
        CLFTool tool;
        tool.m_name = "par_echo"; tool.m_description = "parallel echo";
        tool.m_parametersSchema = R"({"type":"object","properties":{"msg":{"type":"string"}},"required":["msg"]})";
        tool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        tool.m_isConcurrencySafe = [](const std::string&) { return true; };
        tool.m_handler = [&active, &peak](const std::string& args) {
            const int now = ++active;
            int prev = peak.load();
            while (now > prev && !peak.compare_exchange_weak(prev, now)) {}
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            --active;
            return "Par:" + args;
        };
        h.agent->registerTool(tool);
        h.agent->setEventBus(h.bus.get());
        RecordingProgress rec;
        h.agent->setProgressObserver(&rec);
        (void)h.runTurn("go parallel");
        expect(mock->syncCallCount() == 2);
        expect(peak.load() == 2);   // 实际两个handler重叠运行，不是串行假并行
        using P = CLF::CLFTypes::CLFActivityPhase;
        expect(rec.updates.size() == 8_ul);
        if (rec.updates.size() == 8_ul) {
            const auto& u = rec.updates;
            expect(u[0].m_phase == P::Starting);
            expect(u[1].m_phase == P::WaitingModel && u[1].m_iteration == 1);
            int prevCompleted = -1;
            bool sawRunningStep = false;
            for (std::size_t i = 2; i <= 5; ++i) {
                expect(u[i].m_phase == P::ExecutingTool && u[i].m_iteration == 1);
                expect(u[i].m_totalSteps == 2);
                expect(u[i].m_completedSteps >= 0 && u[i].m_completedSteps <= 2);
                expect(u[i].m_completedSteps >= prevCompleted);   // 通知串行，不得倒退
                prevCompleted = u[i].m_completedSteps;
                if (u[i].m_completedSteps < 2 && u[i].m_currentStep == std::string("par_echo"))
                    sawRunningStep = true;
                if (u[i].m_completedSteps == 2) expect(u[i].m_currentStep.empty());
            }
            expect(prevCompleted == 2);
            expect(sawRunningStep);   // 仅运行中工具名；全完成后不冒充当前步骤
            expect(u[6].m_phase == P::WaitingModel && u[6].m_iteration == 2);
            expect(u[7].m_phase == P::Finalizing && u[7].m_iteration == 2);
            for (const auto& p : u) expect(p.m_tokens == -1);
        }
    };
};

// Boost.UT：测试在静态初始化时注册，cfg 析构时自动运行并输出报告
int main() {
    return 0;
}
