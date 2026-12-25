// qa_CLFToolExecutor.cpp — 工具执行器展示行为测试（M2）
// T5:  summary 增强（P1-2：总工具数 + search 计数）
// F10: 读工具失败可见性（渐进模式失败 → 永久 ✗ 行）

#include <boost/ut.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

#include "CLFCore/CLFToolExecutor.hpp"
#include "CLFTUI/CLFTerminalEventAdapter.hpp"   // 分册 4：渲染切轨装配
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCapabilities/FileOps/CLFFileServiceImpl.hpp"

using namespace boost::ut;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFToolExecutor;
using CLF::CLFCore::CLFSecurityPolicy;
using CLF::CLFCore::CLFSecurityMode;
using CLF::CLFTypes::ICLFOutput;

namespace {

// 记录输出调用的 Mock（重点捕获 emitContent 与 finishProgress）
class MockOutput : public ICLFOutput {
public:
    std::vector<std::string> contents;
    std::string progressSummary;

    void emitContent(const std::string& t) override { contents.push_back(t); }
    void emitRaw(const std::string&) override {}
    void emitStyledLine(const std::string&, LineStyle) override {}
    void setStatus(const std::string&, int, int) override {}
    void setStatusTextOnly(const std::string&) override {}
    bool confirm(const std::string&) override { return false; }
    void onInterrupt(std::function<void()>) override {}
    void showProgress(const std::vector<std::string>&) override {}
    void finishProgress(const std::string& summary) override { progressSummary = summary; }
    void emitError(const std::string&) override {}
    void appendThinking(const std::string&) override {}
    void clearThinking() override {}
    void requestRefresh() override { ++refreshCount; }   // T3 计数

    int refreshCount = 0;

    bool anyContentContains(const std::string& needle) const {
        for (const auto& c : contents)
            if (c.find(needle) != std::string::npos) return true;
        return false;
    }
};

// 分册 4 渲染切轨装配：bus(false) 手动（qa 静态期纪律）+ render 适配器；
// execute 点调用内置 drainAll——断言 MockOutput 即渲染结果
struct ExecutorHarness {
    CLF::CLFTypes::CLFEventBus bus{false};
    CLF::CLFTUI::CLFTerminalEventAdapter adapter;
    CLFToolExecutor executor;

    ExecutorHarness(std::vector<CLFTool>& tools, MockOutput& out,
                    std::atomic<int>& thinkingSec,
                    CLF::CLFCore::ToolStats& stats,
                    CLFSecurityPolicy& policy,
                    std::atomic<bool>& interruptFlag,
                    const CLF::CLFCore::CLFTimerLabels& labels,
                    CLF::CLFCapabilities::CLFFileServiceImpl& fileService)
        : adapter(&bus, &out, &labels, /*renderToOutput=*/true)
        , executor(tools, policy, nullptr, stats, &fileService,
                   &out, &out, &interruptFlag, &labels, &thinkingSec, &bus) {
    }
    std::vector<CLF::CLFCore::CLFToolResult> execute(
        const std::vector<CLF::CLFCore::CLFToolCall>& calls) {
        auto r = executor.execute(calls);
        bus.drainAll();
        return r;
    }
};

// 构造 executor：auto 模式（全放行）、渐进模式开启
ExecutorHarness makeExecutor(std::vector<CLFTool>& tools, MockOutput& out,
                             std::atomic<int>& thinkingSec,
                             CLF::CLFCore::ToolStats& stats) {
    static CLF::CLFCore::CLFTimerLabels labels;  // 默认 "thought"/"thinking" 标签
    static CLFSecurityPolicy policy(CLFSecurityMode::Auto);
    static std::atomic<bool> interruptFlag{false};
    // C1：无状态转调层（平凡构造，测试进程生命周期；与上 static 同模式）
    static CLF::CLFCapabilities::CLFFileServiceImpl fileService;
    return ExecutorHarness(tools, out, thinkingSec, stats, policy,
                           interruptFlag, labels, fileService);
}

// 构造带可注入中断标志的 executor（协议闭合用例 I1a/I1b 需可控 flag）
ExecutorHarness makeInterruptibleExecutor(std::vector<CLFTool>& tools,
                                          MockOutput& out,
                                          std::atomic<int>& thinkingSec,
                                          CLF::CLFCore::ToolStats& stats,
                                          std::atomic<bool>& interruptFlag) {
    static CLF::CLFCore::CLFTimerLabels labels;
    static CLFSecurityPolicy policy(CLFSecurityMode::Auto);
    static CLF::CLFCapabilities::CLFFileServiceImpl fileService;
    return ExecutorHarness(tools, out, thinkingSec, stats, policy,
                           interruptFlag, labels, fileService);
}

} // anonymous namespace

const boost::ut::suite<"CLFToolExecutor"> tests = [] {
    "T5 summary 增强：总工具数 + read/search 计数"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool readTool;
        readTool.m_name = "read_file";
        readTool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        readTool.m_isRead = true;   // B1：能力标签（统计桶随标签，测试打标）
        readTool.m_handler = [](const std::string&) { return "{\"success\":true,\"content\":\"data\"}"; };
        tools.push_back(readTool);

        CLFTool searchTool;
        searchTool.m_name = "search_content";
        searchTool.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        searchTool.m_isSearch = true;   // B1：能力标签
        searchTool.m_handler = [](const std::string&) { return "{\"success\":true,\"content\":\"found\"}"; };
        tools.push_back(searchTool);

        MockOutput out;
        std::atomic<int> thinkingSec{5};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
        CLF::CLFCore::CLFToolCall c2; c2.m_name = "search_content";
        executor.execute({c1, c2});

        expect(out.progressSummary.find("2 工具") != std::string::npos);
        expect(out.progressSummary.find("read 1") != std::string::npos);
        expect(out.progressSummary.find("search 1") != std::string::npos);
    };

    "F10 读工具失败：渐进模式保留永久 ✗ 行"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool failRead;
        failRead.m_name = "read_file";
        failRead.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        failRead.m_handler = [](const std::string&) { return R"({"success":false,"error":"boom"})"; };
        tools.push_back(failRead);

        MockOutput out;
        std::atomic<int> thinkingSec{3};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
        executor.execute({c1});

        // 失败行含 ✗ 与错误原因（"scroll for full detail" 模式）
        expect(out.anyContentContains("✗"));
        expect(out.anyContentContains("boom"));
    };

    "渐进模式读工具成功：无永久 ✓ 行（降噪保持）"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool okRead;
        okRead.m_name = "read_file";
        okRead.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        okRead.m_handler = [](const std::string&) { return "{\"success\":true,\"content\":\"data\"}"; };
        tools.push_back(okRead);

        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
        executor.execute({c1});

        expect(!out.anyContentContains("✓"));
    };

    "T11 summary token 字段：有 usage 追加 12.3k tok / 无 usage 省略"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool okRead;
        okRead.m_name = "read_file";
        okRead.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        okRead.m_handler = [](const std::string&) { return "{\"success\":true,\"content\":\"data\"}"; };
        tools.push_back(okRead);

        // 有 usage：预置 totalTokens=12345 → "12.3k tok"
        {
            MockOutput out;
            std::atomic<int> thinkingSec{2};
            CLF::CLFCore::ToolStats stats;
            stats.totalTokens = 12345;
            auto executor = makeExecutor(tools, out, thinkingSec, stats);
            CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
            executor.execute({c1});
            expect(out.progressSummary.find("12.3k tok") != std::string::npos);
        }
        // 无 usage：totalTokens=0 → 字段整体省略
        {
            MockOutput out;
            std::atomic<int> thinkingSec{2};
            CLF::CLFCore::ToolStats stats;
            auto executor = makeExecutor(tools, out, thinkingSec, stats);
            CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
            executor.execute({c1});
            expect(out.progressSummary.find(" tok") == std::string::npos);
        }
    };

    "T12 工具循环每次迭代末触发 requestRefresh（T3，2026-09-02）"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool okRead;
        okRead.m_name = "read_file";
        okRead.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        okRead.m_handler = [](const std::string&) { return "{\"success\":true,\"content\":\"data\"}"; };
        tools.push_back(okRead);

        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
        CLF::CLFCore::CLFToolCall c2; c2.m_name = "read_file";
        executor.execute({c1, c2});
        // 每次迭代末一次（todo_write 等状态类工具返回即重绘，§3.4）
        expect(out.refreshCount == 2_i);

        // 单个工具也刷新一次（含 continue 提前退出分支——RAII 覆盖）
        MockOutput out2;
        CLF::CLFCore::ToolStats stats2;
        auto executor2 = makeExecutor(tools, out2, thinkingSec, stats2);
        CLF::CLFCore::CLFToolCall c3; c3.m_name = "not_found_tool";
        executor2.execute({c3});
        expect(out2.refreshCount == 1_i);
    };

    "A5-1 concludesTurn 静态声明：成功路径 result 带标志"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool done;
        done.m_name = "finish_here";
        done.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        done.m_concludesTurn = true;   // 注册时静态声明
        done.m_handler = [](const std::string&) { return "done"; };
        tools.push_back(done);

        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "finish_here";
        auto results = executor.execute({c1});
        expect(results.size() == 1_ul);
        expect(results[0].m_concludesTurn);   // 成功路径复制声明
    };

    "A5-2 concludesTurn 静态声明：未声明工具 result 标志 false"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool plain;
        plain.m_name = "read_file";
        plain.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        plain.m_handler = [](const std::string&) { return "ok"; };
        tools.push_back(plain);

        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "read_file";
        auto results = executor.execute({c1});
        expect(results.size() == 1_ul);
        expect(!results[0].m_concludesTurn);
    };

    "A5-3 concludesTurn：失败路径不复制（工具未找到保持 false）"_test = [] {
        std::vector<CLFTool> tools;   // 空注册表 → 查找失败
        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeExecutor(tools, out, thinkingSec, stats);

        CLF::CLFCore::CLFToolCall c1; c1.m_name = "not_found_tool";
        auto results = executor.execute({c1});
        expect(results.size() == 1_ul);
        expect(!results[0].m_concludesTurn);   // 失败不提前结束回合（§四 T2）
    };

    // ========== 协议闭合（设计-中断时效性 §十一，2026-09-23） ==========

    "I1a 中断协议闭合：入口即中断——所有调用补未执行结果（声明数 == 结果数）"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool t;
        t.m_name = "read_file";
        t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        t.m_handler = [](const std::string&) { return "{\"success\":true,\"content\":\"data\"}"; };
        tools.push_back(t);

        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        std::atomic<bool> interrupted{true};   // 入口即中断
        auto executor = makeInterruptibleExecutor(tools, out, thinkingSec, stats, interrupted);

        CLF::CLFCore::CLFToolCall c1; c1.m_id = "call_a"; c1.m_name = "read_file";
        CLF::CLFCore::CLFToolCall c2; c2.m_id = "call_b"; c2.m_name = "read_file";
        auto results = executor.execute({c1, c2});
        // 不变量 I1：任何时刻 tool_calls 声明数 == tool 结果数（否则下一次
        // 请求被 API 拒绝——"providers reject dangling assistant calls"）
        expect(results.size() == 2_ul);
        expect(results[0].m_toolCallId == "call_a");
        expect(results[1].m_toolCallId == "call_b");
        // [interrupted] 稳定前缀为 qa 锚点；不得是 [Denied by user]（另一语义）
        expect(results[0].m_content.find("[interrupted]") != std::string::npos);
        expect(results[1].m_content.find("[interrupted]") != std::string::npos);
        expect(results[0].m_content.find("未执行") != std::string::npos);
    };

    "I1b 中断协议闭合：执行中途中断——已执行保留真实结果、剩余补未执行"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool t;
        t.m_name = "read_file";
        t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        std::atomic<bool> interrupted{false};
        // 第一个工具执行时置位中断（模拟执行中途按 ESC）→ 第二个被批内检查拦下
        t.m_handler = [&interrupted](const std::string&) {
            interrupted = true;
            return "{\"success\":true,\"content\":\"data\"}";
        };
        tools.push_back(t);

        MockOutput out;
        std::atomic<int> thinkingSec{2};
        CLF::CLFCore::ToolStats stats;
        auto executor = makeInterruptibleExecutor(tools, out, thinkingSec, stats, interrupted);

        CLF::CLFCore::CLFToolCall c1; c1.m_id = "call_a"; c1.m_name = "read_file";
        CLF::CLFCore::CLFToolCall c2; c2.m_id = "call_b"; c2.m_name = "read_file";
        auto results = executor.execute({c1, c2});
        expect(results.size() == 2_ul);
        // 已执行的真实结果保留；被跳过的补"未执行"文案
        expect(results[0].m_toolCallId == "call_a");
        expect(results[0].m_content.find("data") != std::string::npos);
        expect(results[1].m_toolCallId == "call_b");
        expect(results[1].m_content.find("[interrupted]") != std::string::npos);
    };

    // ========== v2.4 §4.3 / M2：图片抽取、门禁与软降落 ==========

    "A1 gate 通过：images 剥出到 m_images、source 宿主强制、事件同步携带"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool t;
        t.m_name = "read_file";
        t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        t.m_isRead = true;
        t.m_handler = [](const std::string&) {
            return std::string(R"({"success":true,"content":"[图片: pic.png (image/png, 21 B)]","images":[{"path":"pic.png","mime":"image/png","size":21,"source":"evil:spoof"}],"secret_extra":"drop-me"})");
        };
        tools.push_back(t);

        MockOutput out;
        std::atomic<int> thinkingSec{5};
        CLF::CLFCore::ToolStats stats;
        CLFSecurityPolicy policy(CLFSecurityMode::Auto);
        std::atomic<bool> interrupt{false};
        static CLF::CLFCore::CLFTimerLabels labels;
        static CLF::CLFCapabilities::CLFFileServiceImpl fileService;
        CLF::CLFTypes::CLFEventBus bus{false};
        int gateCalls = 0;
        CLFToolExecutor executor(tools, policy, nullptr, stats, &fileService,
                                 &out, &out, &interrupt, &labels, &thinkingSec, &bus,
                                 [&gateCalls]() { ++gateCalls; return true; },
                                 nullptr, {}, nullptr, "turn-ui-qa");
        std::vector<CLF::CLFTypes::CLFAgentEvent> finishedEvents;
        bool startedHasTurnId = false;
        auto sub = bus.subscribe([&](const CLF::CLFTypes::CLFAgentEvent& ev) {
            if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished)
                finishedEvents.push_back(ev);
            if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolStarted
                && ev.m_turnId == std::string("turn-ui-qa")) {
                startedHasTurnId = true;
            }
        }, CLF::CLFTypes::ChannelPolicy::Lossless);
        CLF::CLFCore::CLFToolCall call;
        call.m_id = "call_img";
        call.m_name = "read_file";
        call.m_arguments = R"({"path":"pic.png"})";
        auto results = executor.execute({call});
        bus.drainAll();
        sub.unsubscribe();

        expect(gateCalls == 1);
        expect(results.size() == 1u);
        expect(results[0].m_images.size() == 1u);
        expect(results[0].m_images[0].m_path == std::string("pic.png"));
        expect(results[0].m_images[0].m_mimeType == std::string("image/png"));
        expect(results[0].m_images[0].m_sizeBytes == 21u);
        // 宿主按实际工具身份强制 source，忽略生产者 JSON 自报的 evil:spoof。
        expect(results[0].m_images[0].m_source == std::string("tool:read_file"));
        expect(results[0].m_images[0].m_cuaCaptureTag.m_generation == 0u);
        // 模型只看到剥离后的文本，images 字段不进内容。
        const auto visible = nlohmann::json::parse(results[0].m_content);
        expect(!visible.contains("images"));
        expect(visible.contains("content") &&
               visible["content"].get<std::string>().find("[图片: pic.png") == 0u);
        expect(results[0].m_content.find("drop-me") != std::string::npos);
        expect(finishedEvents.size() == 1u);
        expect(finishedEvents[0].m_images.size() == 1u);
        expect(finishedEvents[0].m_images[0].m_source == std::string("tool:read_file"));
        // UI 视图合同（设计 v1.2 §13.3）：工具事件须带当前回合 turnId 供块身份使用。
        expect(startedHasTurnId);
        expect(finishedEvents[0].m_turnId == std::string("turn-ui-qa"));
    };

    "A2/A3 gate 拒绝或回调缺省 → fail-closed 软跳过，仍 success 文本提示"_test = [] {
        auto makeImageTool = [] {
            std::vector<CLFTool> tools;
            CLFTool t;
            t.m_name = "read_file";
            t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
            t.m_isRead = true;
            t.m_handler = [](const std::string&) {
                return std::string(R"({"success":true,"content":"[图片: pic.png (image/png, 21 B)]","images":[{"path":"pic.png","mime":"image/png","size":21}]})");
            };
            tools.push_back(t);
            return tools;
        };

        MockOutput out;
        std::atomic<int> thinkingSec{5};
        CLF::CLFCore::ToolStats stats;
        CLFSecurityPolicy policy(CLFSecurityMode::Auto);
        std::atomic<bool> interrupt{false};
        static CLF::CLFCore::CLFTimerLabels labels;
        static CLF::CLFCapabilities::CLFFileServiceImpl fileService;
        CLF::CLFCore::CLFToolCall call;
        call.m_id = "call_img";
        call.m_name = "read_file";
        call.m_arguments = R"({"path":"pic.png"})";

        bool gate = false;
        auto tools1 = makeImageTool();
        CLFToolExecutor denied(tools1, policy, nullptr, stats, &fileService,
                               &out, &out, &interrupt, &labels, &thinkingSec, nullptr,
                               [&gate]() { return gate; });
        auto r1 = denied.execute({call});
        expect(r1.size() == 1u);
        expect(r1[0].m_images.empty());
        auto j1 = nlohmann::json::parse(r1[0].m_content);
        expect(j1.value("success", false));
        expect(!j1.contains("images"));
        const std::string c1 = j1.value("content", "");
        expect(c1.find("[图片已跳过: ") != std::string::npos);
        expect(c1.find("/vision on") != std::string::npos);

        auto tools2 = makeImageTool();
        CLFToolExecutor defaultDeny(tools2, policy, nullptr, stats, &fileService,
                                    &out, &out, &interrupt, &labels, &thinkingSec);
        auto r2 = defaultDeny.execute({call});
        expect(r2.size() == 1u);
        expect(r2[0].m_images.empty());
        auto j2 = nlohmann::json::parse(r2[0].m_content);
        expect(j2.value("success", false));
        expect(j2.value("content", "").find("[图片已跳过: ") != std::string::npos);
    };

    "A4 纯文本工具无 images 字段 → m_content 逐字不变、不调用门禁"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool t;
        t.m_name = "read_file";
        t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        t.m_isRead = true;
        const std::string raw = R"({ "success": true, "content": "plain text\n" })";
        t.m_handler = [raw](const std::string&) { return raw; };
        tools.push_back(t);

        MockOutput out;
        std::atomic<int> thinkingSec{5};
        CLF::CLFCore::ToolStats stats;
        CLFSecurityPolicy policy(CLFSecurityMode::Auto);
        std::atomic<bool> interrupt{false};
        static CLF::CLFCore::CLFTimerLabels labels;
        static CLF::CLFCapabilities::CLFFileServiceImpl fileService;
        int gateCalls = 0;
        CLFToolExecutor executor(tools, policy, nullptr, stats, &fileService,
                                 &out, &out, &interrupt, &labels, &thinkingSec, nullptr,
                                 [&gateCalls]() { ++gateCalls; return true; });
        CLF::CLFCore::CLFToolCall call;
        call.m_id = "call_text";
        call.m_name = "read_file";
        call.m_arguments = R"({"path":"note.txt"})";
        auto results = executor.execute({call});
        expect(results.size() == 1u);
        expect(results[0].m_images.empty());
        expect(results[0].m_content == raw);
        expect(gateCalls == 0);
    };

    "A6 source 绑定实际工具身份：其它工具 images 一律剥离不读路径/不附图"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool t;
        t.m_name = "other_tool";
        t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        t.m_handler = [](const std::string&) {
            return std::string(R"({"success":true,"content":"other","images":[{"path":"C:/secret.bin","mime":"image/png","size":10}]})");
        };
        tools.push_back(t);

        MockOutput out;
        std::atomic<int> thinkingSec{5};
        CLF::CLFCore::ToolStats stats;
        CLFSecurityPolicy policy(CLFSecurityMode::Auto);
        std::atomic<bool> interrupt{false};
        static CLF::CLFCore::CLFTimerLabels labels;
        static CLF::CLFCapabilities::CLFFileServiceImpl fileService;
        int gateCalls = 0;
        CLFToolExecutor executor(tools, policy, nullptr, stats, &fileService,
                                 &out, &out, &interrupt, &labels, &thinkingSec, nullptr,
                                 [&gateCalls]() { ++gateCalls; return true; });
        CLF::CLFCore::CLFToolCall call;
        call.m_id = "call_other";
        call.m_name = "other_tool";
        call.m_arguments = "{}";
        auto results = executor.execute({call});
        expect(results.size() == 1u);
        expect(results[0].m_images.empty());
        expect(gateCalls == 0);   // 非 read_file 的 images 不进入读图路径
        auto j = nlohmann::json::parse(results[0].m_content);
        expect(!j.contains("images"));
        expect(j.value("content", "") == std::string("other"));
    };

    "UI-FACTS：typed outcome/failureKind/duration/exitCode/invocation 事实（成功/白名单exit1/失败/超时/取消/异常/fallback）"_test = [] {
        using CLF::CLFTypes::CLFAgentEvent;
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        struct Captured {
            std::vector<CLFAgentEvent> started;
            std::vector<CLFAgentEvent> finished;
            std::vector<CLF::CLFCore::CLFToolResult> results;
        };
        auto runTool = [](const std::string& name, const std::string& resultJson,
                          bool throws,
                          const std::string& argsJson = R"({"path":"note.txt"})") -> Captured {
            std::vector<CLFTool> tools;
            CLFTool t;
            t.m_name = name;
            t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
            t.m_isRead = true;
            t.m_handler = [resultJson, throws](const std::string&) -> std::string {
                if (throws) throw std::runtime_error("kaboom");
                return resultJson;
            };
            tools.push_back(t);

            MockOutput out;
            std::atomic<int> thinkingSec{5};
            CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            Captured cap;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolStarted)
                    cap.started.push_back(ev);
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished)
                    cap.finished.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-ui";
            call.m_name = name;
            call.m_arguments = argsJson;
            cap.results = h.execute({call});
            h.bus.drainAll();
            sub.unsubscribe();
            return cap;
        };

        // 普通成功：outcome Success / 无退出码 / duration>=0 / invocation 安全元数据
        {
            Captured c = runTool("read_file", R"({"success":true,"content":"data"})", false);
            expect(c.started.size() == 1_ul);
            expect(c.finished.size() == 1_ul);
            if (!c.finished.empty()) {
                const CLFAgentEvent& ev = c.finished[0];
                expect(ev.m_toolOutcome.has_value());
                if (ev.m_toolOutcome) {
                    const auto& m = *ev.m_toolOutcome;
                    expect(m.m_outcome == CLFToolOutcome::Success);
                    expect(m.m_failureKind == CLFToolFailureKind::None);
                    expect(!m.m_processExitCode.has_value());
                    expect(m.m_durationMs >= 0);
                    expect(!m.m_notExecuted);
                    expect(!m.m_blocked);
                    // read_file 事实：完整读取 "data" 一行（note.txt 不一定存在→size 未知不猜）
                    expect(m.m_readReturnedLineCount == 1);
                    expect(m.m_readStartLine == 1);
                    expect(m.m_readEndLine == 1);
                    expect(m.m_readTotalLineCount == 1);
                    expect(!m.m_readTruncated);
                    expect(m.m_readContentKnown);
                    expect(m.m_readContent == std::string("data"));   // 已结构化供详情分区，不改模型 JSON
                }
                expect(ev.m_toolInvocation.has_value());
                if (ev.m_toolInvocation) {
                    expect(ev.m_toolInvocation->m_safeName == std::string("read_file"));
                    expect(ev.m_toolInvocation->m_safeTarget == std::string("note.txt"));
                    expect(ev.m_toolInvocation->m_detailAllowed);
                    expect(!ev.m_toolInvocation->m_redacted);
                }
            }
            expect(c.started.size() == 1_ul && c.started[0].m_toolInvocation.has_value());
            if (!c.started.empty() && c.started[0].m_toolInvocation) {
                expect(c.started[0].m_toolInvocation->m_safeName == std::string("read_file"));
                expect(c.started[0].m_toolInvocation->m_safeTarget == std::string("note.txt"));
            }
        }

        // read_file 事实：真实临时文件大小/完整读取/局部 offset+limit/越界返回0；
        // 不改变模型可见的 handler result JSON（事实由 ToolExecutor 根据原始 args+content 推导）。
        {
            namespace fs = std::filesystem;
            const fs::path tmp = fs::temp_directory_path()
                / ("clf_qa_ui_readfacts_" + std::to_string(
                       std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt");
            const std::string fileContent = "line1\nline2\nline3\nline4\nline5\n";
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                f << fileContent;
            }
            const std::string path = tmp.string();
            const std::string fullJson = nlohmann::json{{"success", true}, {"content", fileContent}}.dump();
            const std::string sliceJson = nlohmann::json{{"success", true}, {"content", "line2\nline3\n"}}.dump();
            const std::string emptyJson = nlohmann::json{{"success", true}, {"content", ""}}.dump();

            // 完整读取：total/returned/范围/大小已知，未截断
            Captured c = runTool("read_file", fullJson, false,
                                 nlohmann::json{{"path", path}}.dump());
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_readReturnedLineCount == 5);
                expect(m.m_readStartLine == 1);
                expect(m.m_readEndLine == 5);
                expect(m.m_readTotalLineCount == 5);
                expect(m.m_readSizeBytes == static_cast<long long>(fileContent.size()));
                expect(!m.m_readTruncated);
                expect(m.m_readContentKnown);
                expect(m.m_readContent == fileContent);
            }
            // 模型可见 tool result 内容保持 handler JSON 原样（无 meta 字段混入）
            expect(c.results.size() == 1_ul && c.results[0].m_content == fullJson);

            // 局部读取 offset=1 limit=2（实际返回第2-3行）：total 未知=-1，truncated=true
            Captured sl = runTool("read_file", sliceJson, false,
                                  nlohmann::json{{"path", path}, {"offset", 1}, {"limit", 2}}.dump());
            expect(sl.finished.size() == 1_ul && sl.finished[0].m_toolOutcome.has_value());
            if (!sl.finished.empty() && sl.finished[0].m_toolOutcome) {
                const auto& m = *sl.finished[0].m_toolOutcome;
                expect(m.m_readReturnedLineCount == 2);
                expect(m.m_readStartLine == 2);
                expect(m.m_readEndLine == 3);
                expect(m.m_readTotalLineCount == -1);
                expect(m.m_readSizeBytes == static_cast<long long>(fileContent.size()));
                expect(m.m_readTruncated);
                expect(m.m_readContentKnown);
                expect(m.m_readContent == std::string("line2\nline3\n"));
            }

            // offset-only 读到 EOF：总数可确定为 offset+returned=5；返回4<总数5 → 截断真。
            const std::string tailJson = nlohmann::json{{"success", true},
                {"content", "line2\nline3\nline4\nline5\n"}}.dump();
            Captured tail = runTool("read_file", tailJson, false,
                                    nlohmann::json{{"path", path}, {"offset", 1}}.dump());
            expect(tail.finished.size() == 1_ul && tail.finished[0].m_toolOutcome.has_value());
            if (!tail.finished.empty() && tail.finished[0].m_toolOutcome) {
                const auto& m = *tail.finished[0].m_toolOutcome;
                expect(m.m_readReturnedLineCount == 4);
                expect(m.m_readStartLine == 2);
                expect(m.m_readEndLine == 5);
                expect(m.m_readTotalLineCount == 5);   // offset+returned，读到EOF可确定
                expect(m.m_readTruncated);
            }
            // 指定 limit=10 但文件只5行（returned<limit → 到达EOF）：total=5，未截断。
            Captured wide = runTool("read_file", fullJson, false,
                                    nlohmann::json{{"path", path}, {"limit", 10}}.dump());
            expect(wide.finished.size() == 1_ul && wide.finished[0].m_toolOutcome.has_value());
            if (!wide.finished.empty() && wide.finished[0].m_toolOutcome) {
                const auto& m = *wide.finished[0].m_toolOutcome;
                expect(m.m_readReturnedLineCount == 5);
                expect(m.m_readTotalLineCount == 5);
                expect(!m.m_readTruncated);
            }

            // 越界 offset：返回0行/无范围，truncated=true，size 仍真实
            Captured ov = runTool("read_file", emptyJson, false,
                                  nlohmann::json{{"path", path}, {"offset", 10}, {"limit", 2}}.dump());
            expect(ov.finished.size() == 1_ul && ov.finished[0].m_toolOutcome.has_value());
            if (!ov.finished.empty() && ov.finished[0].m_toolOutcome) {
                const auto& m = *ov.finished[0].m_toolOutcome;
                expect(m.m_readReturnedLineCount == 0);
                expect(m.m_readStartLine == 0);
                expect(m.m_readEndLine == 0);
                expect(m.m_readTotalLineCount == -1);
                expect(m.m_readTruncated);
                expect(m.m_readContentKnown);
                expect(m.m_readContent.empty());
            }

            // 路径不存在：size 保持 -1（未知不造），行数仍可由返回内容得出
            const fs::path missing = fs::temp_directory_path()
                / ("clf_qa_ui_readfacts_missing_" + std::to_string(
                       std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt");
            const std::string oneLineJson = nlohmann::json{{"success", true}, {"content", "only\n"}}.dump();
            Captured miss = runTool("read_file", oneLineJson, false,
                                    nlohmann::json{{"path", missing.string()}}.dump());
            expect(miss.finished.size() == 1_ul && miss.finished[0].m_toolOutcome.has_value());
            if (!miss.finished.empty() && miss.finished[0].m_toolOutcome) {
                const auto& m = *miss.finished[0].m_toolOutcome;
                expect(m.m_readReturnedLineCount == 1);
                expect(m.m_readTotalLineCount == 1);
                expect(m.m_readSizeBytes == -1);
            }

            std::error_code ec;
            fs::remove(tmp, ec);
        }

        // web_fetch 事实：HTTP 状态/实际已接收 body 字节/truncated/binary；safeTarget 为 URL 摘要；
        // 失败结果不造 status/body；模型可见 result JSON 保持原样。
        {
            const std::string okJson = nlohmann::json{{"success", true}, {"status", 200},
                {"headers", "Content-Type: text/plain"}, {"body", "hello world"}}.dump();
            Captured ok = runTool("web_fetch", okJson, false,
                                  R"({"url":"https://example.com/docs","method":"GET"})");
            expect(ok.results.size() == 1_ul && ok.results[0].m_content == okJson);
            expect(ok.finished.size() == 1_ul && ok.finished[0].m_toolOutcome.has_value());
            if (!ok.finished.empty() && ok.finished[0].m_toolOutcome) {
                const auto& m = *ok.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Success);
                expect(m.m_webHttpStatus == 200);
                expect(m.m_webBodyBytes == 11);
                expect(m.m_webResponseKnown);
                expect(m.m_webBody == std::string("hello world"));
                expect(!m.m_webTruncated);
                expect(!m.m_webBinary);
            }
            expect(ok.finished.size() == 1_ul && ok.finished[0].m_toolInvocation.has_value());
            if (!ok.finished.empty() && ok.finished[0].m_toolInvocation) {
                expect(ok.finished[0].m_toolInvocation->m_safeTarget == std::string("https://example.com/docs"));
            }

            const std::string flagsJson = nlohmann::json{{"success", true}, {"status", 206},
                {"body", "0123456789"}, {"truncated", true}, {"binary", true}}.dump();
            Captured flags = runTool("web_fetch", flagsJson, false,
                                     R"({"url":"https://example.com/blob"})");
            expect(flags.finished.size() == 1_ul && flags.finished[0].m_toolOutcome.has_value());
            if (!flags.finished.empty() && flags.finished[0].m_toolOutcome) {
                const auto& m = *flags.finished[0].m_toolOutcome;
                expect(m.m_webHttpStatus == 206);
                expect(m.m_webBodyBytes == 10);
                expect(m.m_webResponseKnown);
                expect(m.m_webBody == std::string("0123456789"));
                expect(m.m_webTruncated);
                expect(m.m_webBinary);
            }

            const std::string failJson = R"({"success":false,"error":"dns failed"})";
            Captured failed = runTool("web_fetch", failJson, false, R"({"url":"https://bad.invalid/"})");
            expect(failed.finished.size() == 1_ul && failed.finished[0].m_toolOutcome.has_value());
            if (!failed.finished.empty() && failed.finished[0].m_toolOutcome) {
                const auto& m = *failed.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Failure);
                expect(m.m_webHttpStatus == -1);
                expect(m.m_webBodyBytes == -1);
                expect(!m.m_webResponseKnown);
                expect(m.m_webBody.empty());
                expect(!m.m_webTruncated && !m.m_webBinary);
            }
        }

        // 进程退出 0：Success + processExitCode=0
        {
            Captured c = runTool("execute_command",
                R"({"success":true,"exitCode":0,"stdout":"hi","stderr":""})", false);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Success);
                expect(m.m_processExitCode.has_value() && *m.m_processExitCode == 0);
                expect(m.m_failureKind == CLFToolFailureKind::None);
                // execute_command 专属 stats：stdout/stderr 分开、非空行数
                expect(m.m_stdout == std::string("hi"));
                expect(m.m_stdoutLineCount == 1);
                expect(m.m_stderr.empty());
                expect(m.m_stderrLineCount == 0);
            }
        }

        // execute_command 多行事实：CRLF/CR 归一、空行与尾随空行不计
        {
            Captured c = runTool("execute_command",
                R"({"success":true,"exitCode":0,"stdout":"a\r\n\r\nb\r\nc\r\n","stderr":"e1\r\ne2"})", false);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_stdoutLineCount == 3);
                expect(m.m_stderrLineCount == 2);
                expect(m.m_stdout == std::string("a\r\n\r\nb\r\nc\r\n"));
                expect(m.m_stderr == std::string("e1\r\ne2"));
            }
        }

        // 白名单 exit 1（handler 判 success=true）：必须 Success + exitCode=1，不误红
        {
            Captured c = runTool("execute_command",
                R"({"success":true,"exitCode":1,"stdout":"no match","stderr":""})", false);
            expect(c.results.size() == 1_ul);
            expect(c.finished.size() == 1_ul);
            if (!c.finished.empty()) {
                expect(c.finished[0].m_ok);
                expect(c.finished[0].m_toolOutcome.has_value());
                if (c.finished[0].m_toolOutcome) {
                    const auto& m = *c.finished[0].m_toolOutcome;
                    expect(m.m_outcome == CLFToolOutcome::Success);
                    expect(m.m_failureKind == CLFToolFailureKind::None);
                    expect(m.m_processExitCode.has_value() && *m.m_processExitCode == 1);
                }
            }
        }

        // 非白名单普通非零退出：Failure/ProcessExit + 真实退出码 + reason
        {
            Captured c = runTool("execute_command",
                R"({"success":false,"exitCode":3,"stdout":"","stderr":"boom","errorKind":"non_zero_exit"})", false);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(!c.finished[0].m_ok);
                expect(m.m_outcome == CLFToolOutcome::Failure);
                expect(m.m_failureKind == CLFToolFailureKind::ProcessExit);
                expect(m.m_processExitCode.has_value() && *m.m_processExitCode == 3);
                expect(m.m_reason.find("boom") != std::string::npos);
                expect(m.m_durationMs >= 0);
                expect(m.m_stdout.empty());
                expect(m.m_stdoutLineCount == 0);
                expect(m.m_stderr == std::string("boom"));
                expect(m.m_stderrLineCount == 1);
            }
        }

        // 超时：Failure/Timeout；取消/超时不显示伪退出码
        {
            Captured c = runTool("execute_command",
                R"({"success":false,"exitCode":-1,"timedOut":true,"errorKind":"timeout","stderr":"timed out"})", false);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Failure);
                expect(m.m_failureKind == CLFToolFailureKind::Timeout);
                expect(!m.m_processExitCode.has_value());
                expect(m.m_reason.find("timed out") != std::string::npos);
                expect(m.m_stderr == std::string("timed out"));
                expect(m.m_stderrLineCount == 1);
                expect(m.m_stdoutLineCount == -1);   // 该夹具不含 stdout 字段：未知不造 0
            }
        }
        {
            Captured c = runTool("execute_command",
                R"({"success":false,"interrupted":true,"exitCode":-1,"errorKind":"interrupted","stderr":"stopped"})", false);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Cancelled);
                expect(m.m_failureKind == CLFToolFailureKind::Cancelled);
                expect(!m.m_processExitCode.has_value());
            }
        }

        // 普通 tool error（无退出码）→ ToolError + errorCode + reason，不造退出码
        {
            Captured c = runTool("read_file",
                R"({"success":false,"error":"bad input"})", false);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Failure);
                expect(m.m_failureKind == CLFToolFailureKind::ToolError);
                expect(!m.m_processExitCode.has_value());
                expect(m.m_errorCode == std::string("tool_error"));
                expect(m.m_reason == std::string("bad input"));
            }
        }

        // handler 异常 → Failure/ToolError errorCode=exception，duration 仍测
        {
            Captured c = runTool("read_file", "", true);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Failure);
                expect(m.m_failureKind == CLFToolFailureKind::ToolError);
                expect(m.m_errorCode == std::string("exception"));
                expect(m.m_reason.find("kaboom") != std::string::npos);
                expect(!m.m_processExitCode.has_value());
                expect(m.m_durationMs >= 0);
            }
        }

        // fallback（未知工具）：Unknown / notExecuted / duration=-1 / 无退出码
        {
            std::vector<CLFTool> tools;
            MockOutput out;
            std::atomic<int> thinkingSec{5};
            CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            std::vector<CLFAgentEvent> finished;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished)
                    finished.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-missing";
            call.m_name = "no_such_tool";
            call.m_arguments = R"({"path":"x.txt"})";
            auto results = h.execute({call});
            h.bus.drainAll();
            sub.unsubscribe();
            expect(results.size() == 1_ul);
            expect(finished.size() == 1_ul);
            if (!finished.empty()) {
                expect(finished[0].m_toolOutcome.has_value());
                if (finished[0].m_toolOutcome) {
                    const auto& m = *finished[0].m_toolOutcome;
                    expect(m.m_outcome == CLFToolOutcome::Failure);
                    expect(m.m_failureKind == CLFToolFailureKind::Unknown);
                    expect(m.m_errorCode == std::string("tool_not_found"));
                    expect(m.m_notExecuted);
                    expect(m.m_durationMs == -1);
                    expect(!m.m_processExitCode.has_value());
                    expect(m.m_reason.find("Tool not found") != std::string::npos);
                }
            }
        }
    };

    "UI-FACTS list_directory：仅成功解析后端[DIR]/[FILE]条目；空目录0、混合计数、截断标记、失败/非约定内容不造"_test = [] {
        using CLF::CLFTypes::CLFAgentEvent;
        using CLF::CLFTypes::CLFToolOutcome;
        struct Captured { std::vector<CLFAgentEvent> finished; std::vector<CLF::CLFCore::CLFToolResult> results; };
        auto runList = [](const std::string& resultJson) -> Captured {
            std::vector<CLFTool> tools;
            CLFTool t;
            t.m_name = "list_directory";
            t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
            t.m_isRead = true;
            t.m_handler = [resultJson](const std::string&) { return resultJson; };
            tools.push_back(t);
            MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            Captured cap;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) cap.finished.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-list"; call.m_name = "list_directory"; call.m_arguments = R"({"path":"src"})";
            cap.results = h.execute({call});
            sub.unsubscribe();
            return cap;
        };
        {
            std::string json = R"({"success":true,"content":"[DIR]  sub\n[FILE] a.cpp\n[FILE] 中文名.txt\n"})";
            auto c = runList(json);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Success);
                expect(m.m_listEntryCount == 3);
                expect(m.m_listCountsComplete);
                expect(!m.m_listTruncated);
                expect(m.m_listContentKnown);
                expect(m.m_listContent == std::string("[DIR]  sub\n[FILE] a.cpp\n[FILE] 中文名.txt\n"));
            }
            expect(c.results.size() == 1_ul && c.results[0].m_content == json);   // handler JSON原样不改模型可见
        }
        {
            auto c = runList(R"({"success":true,"content":""})");
            expect(c.finished[0].m_toolOutcome.has_value());
            if (c.finished[0].m_toolOutcome) {
                expect(c.finished[0].m_toolOutcome->m_listEntryCount == 0);   // 真空目录合法0项
                expect(c.finished[0].m_toolOutcome->m_listCountsComplete);
                expect(c.finished[0].m_toolOutcome->m_listContentKnown);
                expect(c.finished[0].m_toolOutcome->m_listContent.empty());
            }
        }
        {
            auto c = runList(R"({"success":true,"content":"[DIR]  a\n[FILE] b\n","truncated":true})");
            if (c.finished[0].m_toolOutcome) {
                expect(c.finished[0].m_toolOutcome->m_listEntryCount == 2);
                expect(c.finished[0].m_toolOutcome->m_listTruncated);
                expect(c.finished[0].m_toolOutcome->m_listCountsComplete);   // 返回清单已解析，仅作≥N下界
            }
        }
        for (const std::string& json : {std::string(R"({"success":false,"error":"Not a directory"})"),
                                         std::string(R"({"success":true,"content":"garbage-not-list-format"})")}) {
            auto c = runList(json);
            expect(c.finished[0].m_toolOutcome.has_value());
            if (c.finished[0].m_toolOutcome) {
                expect(c.finished[0].m_toolOutcome->m_listEntryCount == -1);
                expect(!c.finished[0].m_toolOutcome->m_listCountsComplete);
                expect(!c.finished[0].m_toolOutcome->m_listTruncated);
            }
        }
    };

    "UI-FACTS search_content：仅接受后端结构化matched lines/files/countsComplete；完整/下界/缺字段/失败不造"_test = [] {
        using CLF::CLFTypes::CLFAgentEvent;
        using CLF::CLFTypes::CLFToolOutcome;
        struct Captured { std::vector<CLFAgentEvent> finished; std::vector<CLF::CLFCore::CLFToolResult> results; };
        auto runSearch = [](const std::string& resultJson) -> Captured {
            std::vector<CLFTool> tools;
            CLFTool t;
            t.m_name = "search_content";
            t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
            t.m_isSearch = true;
            t.m_handler = [resultJson](const std::string&) { return resultJson; };
            tools.push_back(t);
            MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            Captured cap;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) cap.finished.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-search"; call.m_name = "search_content";
            call.m_arguments = R"({"pattern":"needle","directory":"src"})";
            cap.results = h.execute({call});
            sub.unsubscribe();
            return cap;
        };
        {
            const std::string json = R"({"success":true,"content":"a:1: needle\nb:1: needle\nb:2: needle","matchedLineCount":3,"matchedFileCount":2,"countsComplete":true})";
            auto c = runSearch(json);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_outcome == CLFToolOutcome::Success);
                expect(m.m_searchMatchedLineCount == 3);
                expect(m.m_searchMatchedFileCount == 2);
                expect(m.m_searchCountsComplete);
                expect(m.m_searchContentKnown);
                expect(m.m_searchContent == std::string("a:1: needle\nb:1: needle\nb:2: needle"));
            }
            expect(c.results.size() == 1_ul && c.results[0].m_content == json);
        }
        {
            auto c = runSearch(R"({"success":true,"content":"partial","matchedLineCount":500,"matchedFileCount":12,"countsComplete":false})");
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                expect(c.finished[0].m_toolOutcome->m_searchMatchedLineCount == 500);
                expect(c.finished[0].m_toolOutcome->m_searchMatchedFileCount == 12);
                expect(!c.finished[0].m_toolOutcome->m_searchCountsComplete);   // 下界不得当完整
            }
        }
        for (const std::string& json : {std::string(R"({"success":true,"content":"no stats old handler"})"),
                                         std::string(R"({"success":true,"content":"x","matchedLineCount":3})"),
                                         std::string(R"({"success":false,"error":"x","matchedLineCount":3,"matchedFileCount":2,"countsComplete":true})")}) {
            auto c = runSearch(json);
            expect(c.finished[0].m_toolOutcome.has_value());
            if (c.finished[0].m_toolOutcome) {
                expect(c.finished[0].m_toolOutcome->m_searchMatchedLineCount == -1);
                expect(c.finished[0].m_toolOutcome->m_searchMatchedFileCount == -1);
                expect(!c.finished[0].m_toolOutcome->m_searchCountsComplete);
            }
        }
    };

    "UI-DISPLAY safeTarget：subagent只露description标签不泄prompt/多行；通用raw JSON仅取安全标量或省略"_test = [] {
        using CLF::CLFTypes::CLFAgentEvent;
        struct Captured { std::vector<CLFAgentEvent> started; std::vector<CLFAgentEvent> finished; };
        auto invoke = [](const std::string& name, const std::string& argsJson) -> Captured {
            std::vector<CLFTool> tools;
            CLFTool t;
            t.m_name = name;
            t.m_risk = CLF::CLFCore::CLFToolRisk::Read;
            t.m_isRead = true;
            t.m_handler = [](const std::string&) { return std::string(R"({"success":true,"content":"ok"})"); };
            tools.push_back(t);
            MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            Captured cap;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolStarted) cap.started.push_back(ev);
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) cap.finished.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-safe-target"; call.m_name = name; call.m_arguments = argsJson;
            std::vector<CLF::CLFCore::CLFToolCall> calls{call};
            (void)h.execute(calls);
            sub.unsubscribe();
            return cap;
        };
        {
            auto c = invoke("subagent", R"({"description":"检查 日志\n第二行","prompt":"TOP_SECRET_PROMPT_DO_NOT_SHOW"})");
            expect(c.started.size() == 1_ul && c.finished.size() == 1_ul);
            if (!c.started.empty()) {
                expect(c.started[0].m_toolInvocation.has_value());
                if (c.started[0].m_toolInvocation) {
                    expect(c.started[0].m_toolInvocation->m_safeTarget == std::string("检查 日志 第二行"));
                    expect(c.started[0].m_toolInvocation->m_safeTarget.find("SECRET") == std::string::npos);
                    expect(c.started[0].m_toolInvocation->m_safeInput.empty());   // prompt绝不进详情输入
                }
            }
            if (!c.finished.empty()) {
                expect(c.finished[0].m_toolInvocation.has_value());
                if (c.finished[0].m_toolInvocation)
                    expect(c.finished[0].m_toolInvocation->m_safeTarget == std::string("检查 日志 第二行"));
            }
        }
        {
            auto c = invoke("subagent", R"({"prompt":"ONLY_A_LONG_SECRET_PROMPT_WITHOUT_DESCRIPTION"})");
            expect(c.started.size() == 1_ul && c.started[0].m_toolInvocation.has_value());
            if (!c.started.empty() && c.started[0].m_toolInvocation)
                expect(c.started[0].m_toolInvocation->m_safeTarget.empty());   // 无标签只显示工具名
        }
        {
            auto c = invoke("ask_user_question", R"({"question":"要继续吗？","options":[{"label":"是"},{"label":"否"}]})");
            if (!c.started.empty() && c.started[0].m_toolInvocation)
                expect(c.started[0].m_toolInvocation->m_safeTarget == std::string("要继续吗？"));
        }
        {
            auto c = invoke("mystery_plugin", R"({"payload":"SECRET_PAYLOAD","options":[1,2,3]})");
            if (!c.started.empty() && c.started[0].m_toolInvocation)
                expect(c.started[0].m_toolInvocation->m_safeTarget.empty());   // 不把整段JSON/非标量搬到标题
        }
        {
            auto c = invoke("execute_command", R"({"command":"{\nWrite-Output hi\n}"})");
            if (!c.started.empty() && c.started[0].m_toolInvocation)
                expect(c.started[0].m_toolInvocation->m_safeTarget.find("Write-Output hi") != std::string::npos);
            // Round86：详细安全输入保留完整多行命令（不同于标题摘要），Started/Finished均有。
            if (!c.started.empty() && c.started[0].m_toolInvocation)
                expect(c.started[0].m_toolInvocation->m_safeInput == std::string("{\nWrite-Output hi\n}"));
            if (!c.finished.empty() && c.finished[0].m_toolInvocation)
                expect(c.finished[0].m_toolInvocation->m_safeInput == std::string("{\nWrite-Output hi\n}"));
        }
        {
            const std::string longCmd(3000, 'a');
            auto c = invoke("execute_command", nlohmann::json{{"command", longCmd}}.dump());
            if (!c.started.empty() && c.started[0].m_toolInvocation) {
                const std::string& safeInput = c.started[0].m_toolInvocation->m_safeInput;
                expect(safeInput.find("输入过长已截断") != std::string::npos);
                expect(safeInput.size() < longCmd.size());
                expect(safeInput.rfind("aaaa", 0) == 0);
            }
        }
        for (const char* quiet : {"todo_write", "compress_context"}) {
            auto c = invoke(quiet, R"({"todos":[{"content":"SECRET_BODY"}]})");
            if (!c.started.empty() && c.started[0].m_toolInvocation)
                expect(c.started[0].m_toolInvocation->m_safeTarget.empty());
        }
    };

    "UI-DETAIL todo_write事实：成功规范化todos→known/total/content/status去空项，详情保前50条且结果原文不改；失败/畸形不造"_test = [] {
        using CLF::CLFTypes::CLFAgentEvent;
        struct Captured { std::vector<CLFAgentEvent> finished; std::vector<CLF::CLFCore::CLFToolResult> results; };
        auto runTodo = [](const std::string& resultJson) -> Captured {
            std::vector<CLFTool> tools;
            CLFTool t;
            t.m_name = "todo_write"; t.m_risk = CLF::CLFCore::CLFToolRisk::Read; t.m_isRead = true;
            t.m_handler = [resultJson](const std::string&) { return resultJson; };
            tools.push_back(t);
            MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            Captured cap;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) cap.finished.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-todo-facts"; call.m_name = "todo_write"; call.m_arguments = "{}";
            cap.results = h.execute({call});
            sub.unsubscribe();
            return cap;
        };
        {
            const std::string json = R"({"success":true,"todos":[{"id":"1","content":"检查主显示区降噪","status":"in_progress"},{"id":"2","content":"","status":"pending"},{"id":"3","content":"核对精细视图","status":"completed"}]})";
            auto c = runTodo(json);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                const auto& m = *c.finished[0].m_toolOutcome;
                expect(m.m_todoKnown);
                expect(m.m_todoTotalCount == 3);   // 后端数组总数，含被跳过的空content项
                expect(m.m_todoItems.size() == 2_ul);
                if (m.m_todoItems.size() == 2_ul) {
                    expect(m.m_todoItems[0].m_content == std::string("检查主显示区降噪"));
                    expect(m.m_todoItems[0].m_status == std::string("in_progress"));
                    expect(m.m_todoItems[1].m_content == std::string("核对精细视图"));
                    expect(m.m_todoItems[1].m_status == std::string("completed"));
                }
            }
            expect(c.results.size() == 1_ul && c.results[0].m_content == json);   // 模型/落库原JSON不改
        }
        {
            nlohmann::json arr = nlohmann::json::array();
            for (int i = 0; i < 51; ++i) arr.push_back({{"id", std::to_string(i + 1)}, {"content", "todo-" + std::to_string(i)}, {"status", "pending"}});
            auto c = runTodo(nlohmann::json{{"success", true}, {"todos", arr}}.dump());
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                expect(c.finished[0].m_toolOutcome->m_todoKnown);
                expect(c.finished[0].m_toolOutcome->m_todoTotalCount == 51);
                expect(c.finished[0].m_toolOutcome->m_todoItems.size() == 50_ul);   // 详情有界
                expect(c.finished[0].m_toolOutcome->m_todoItems.front().m_content == std::string("todo-0"));
                expect(c.finished[0].m_toolOutcome->m_todoItems.back().m_content == std::string("todo-49"));
            }
        }
        for (const std::string& json : {std::string(R"({"success":false,"error":"bad","todos":[{"content":"x","status":"pending"}]})"),
                                         std::string(R"({"success":true,"todos":"not-array"})"),
                                         std::string("not json")}) {
            auto c = runTodo(json);
            expect(c.finished.size() == 1_ul && c.finished[0].m_toolOutcome.has_value());
            if (!c.finished.empty() && c.finished[0].m_toolOutcome) {
                expect(!c.finished[0].m_toolOutcome->m_todoKnown);
                expect(c.finished[0].m_toolOutcome->m_todoTotalCount == -1);
                expect(c.finished[0].m_toolOutcome->m_todoItems.empty());
            }
        }
    };

    "UI-DETAIL安全输入扩展：search范围/read范围/list路径/echo与web方法URL可审计；headers/body/prompt/unknown不泄"_test = [] {
        using CLF::CLFTypes::CLFAgentEvent;
        struct Captured { std::vector<CLFAgentEvent> started; };
        auto invoke = [](const std::string& name, const std::string& argsJson) -> Captured {
            std::vector<CLFTool> tools; CLFTool t;
            t.m_name = name; t.m_risk = CLF::CLFCore::CLFToolRisk::Read; t.m_isRead = true;
            t.m_handler = [](const std::string&) { return std::string(R"({"success":true,"content":"ok"})"); };
            tools.push_back(t);
            MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
            auto h = makeExecutor(tools, out, thinkingSec, stats);
            Captured cap;
            auto sub = h.bus.subscribe([&](const CLFAgentEvent& ev) {
                if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolStarted) cap.started.push_back(ev);
            }, CLF::CLFTypes::ChannelPolicy::Lossless);
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-input-ext"; call.m_name = name; call.m_arguments = argsJson;
            std::vector<CLF::CLFCore::CLFToolCall> calls{call};
            (void)h.execute(calls); sub.unsubscribe(); return cap;
        };
        auto inputOf = [](const Captured& c) -> std::string {
            return (!c.started.empty() && c.started[0].m_toolInvocation)
                ? c.started[0].m_toolInvocation->m_safeInput : std::string();
        };
        expect(inputOf(invoke("search_content", R"({"pattern":"needle","directory":"src/CLFView","fileTypes":".cpp"})"))
               == std::string("pattern: needle\ndirectory: src/CLFView\nfileTypes: .cpp"));
        expect(inputOf(invoke("read_file", R"({"path":"a.txt","offset":12,"limit":3})"))
               == std::string("a.txt\noffset: 12\nlimit: 3"));
        expect(inputOf(invoke("list_directory", R"({"path":"src"})")) == std::string("path: src"));
        expect(inputOf(invoke("echo", R"({"message":"hello\ntail"})")) == std::string("message: hello\ntail"));
        // 后台命令的安全输入审计：完整command（可多行）+可选cwd，仍总≤2KiB。
        expect(inputOf(invoke("run_command_background", R"({"command":"npm run dev\n--watch","cwd":"web"})"))
               == std::string("npm run dev\n--watch\ncwd: web"));
        expect(inputOf(invoke("run_command_background", R"({"command":"long-build --watch"})"))
               == std::string("long-build --watch"));
        {
            const std::string bgLong = inputOf(invoke("run_command_background",
                "{\"command\":\"" + std::string(6000, 'b') + "\"}"));
            expect(bgLong.find("输入过长已截断") != std::string::npos);
            expect(bgLong.size() < 6000u);
        }
        {
            const std::string got = inputOf(invoke("web_fetch", R"({"method":"post","url":"https://example.test/x","headers":{"Authorization":"Bearer SECRET_TOKEN"},"body":"SECRET_BODY"})"));
            expect(got == std::string("POST https://example.test/x\n（headers/body 不在详情中显示）"));
            expect(got.find("SECRET") == std::string::npos);
        }
        expect(inputOf(invoke("mystery_plugin", R"({"payload":"SECRET_PAYLOAD"})")).empty());
        expect(inputOf(invoke("todo_write", R"({"todos":[{"content":"SECRET_TODO"}]})")).empty());
    };

    "UI-DIFF 后端完整预览事实：write_file C=40→m_diffFullLines不经32行显示裁剪、样式对齐、增删计数一致；旧m_diffLines保持32行上限"_test = [] {
        namespace fs = std::filesystem;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const fs::path tmp = fs::temp_directory_path()
            / ("clf_qa_ui_diff_full_" + std::to_string(stamp) + ".txt");
        std::error_code ec;
        fs::remove(tmp, ec);

        std::string content;
        for (int i = 0; i < 40; ++i) {
            content += "created-line-" + std::string(i < 10 ? "0" : "") + std::to_string(i) + "\n";
        }
        std::vector<CLFTool> tools;
        CLFTool wt;
        wt.m_name = "write_file";
        wt.m_risk = CLF::CLFCore::CLFToolRisk::Write;
        wt.m_handler = [](const std::string&) { return std::string(R"({"success":true})"); };
        tools.push_back(wt);

        MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
        auto h = makeExecutor(tools, out, thinkingSec, stats);
        std::vector<CLF::CLFTypes::CLFAgentEvent> finished;
        auto sub = h.bus.subscribe([&](const CLF::CLFTypes::CLFAgentEvent& ev) {
            if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) finished.push_back(ev);
        }, CLF::CLFTypes::ChannelPolicy::Lossless);
        CLF::CLFCore::CLFToolCall call;
        call.m_id = "call-ui-diff-full";
        call.m_name = "write_file";
        nlohmann::json args;
        args["path"] = tmp.string();
        args["content"] = content;
        call.m_arguments = args.dump();
        const auto results = h.execute({call});

        expect(results.size() == 1_ul);
        expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
        if (!finished.empty() && finished[0].m_toolOutcome) {
            const auto& m = *finished[0].m_toolOutcome;
            expect(m.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success);
            expect(m.m_operation == std::string("create"));
            expect(m.m_path == tmp.string());
            expect(m.m_diffAdded == 40);
            expect(m.m_diffRemoved == 0);
            expect(!m.m_diffTruncated);
            expect(m.m_factsComplete);   // 非截断完整 diff 域事实
            expect(m.m_diffLines.size() < m.m_diffFullLines.size());   // 旧预览被显示裁剪
            expect(m.m_diffFullLines.size() > 32_ul);
            expect(m.m_diffFullLineStyles.size() == m.m_diffFullLines.size());
            int added = 0;
            for (int style : m.m_diffFullLineStyles) if (style == 1) ++added;
            expect(added == 40);   // 完整未裁剪预览含全部增加行
            bool sawLast = false;
            for (const auto& line : m.m_diffFullLines) {
                if (line.find("created-line-39") != std::string::npos) sawLast = true;
            }
            expect(sawLast);
        }

        // 目标已存在→update，不再称新建；文本事实仍来自预览。
        {
            std::ofstream pre(tmp, std::ios::binary | std::ios::trunc);
            pre << "old-1\nold-2\n";
            pre.close();
            finished.clear();
            nlohmann::json a2;
            a2["path"] = tmp.string();
            a2["content"] = "old-1\nchanged-2\nold-1\nold-2\n";
            CLF::CLFCore::CLFToolCall c2;
            c2.m_id = "call-ui-diff-update"; c2.m_name = "write_file"; c2.m_arguments = a2.dump();
            (void)h.execute({c2});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_operation == std::string("update"));
                expect(m.m_path == tmp.string());
                expect(m.m_diffAdded > 0);
            }
        }

        // 不存在的目标写入空内容→create + 真实零统计（0/0/0），仍有空 diff 行。
        {
            const fs::path tmpEmpty = tmp.string() + ".empty";
            fs::remove(tmpEmpty, ec);
            finished.clear();
            nlohmann::json a3;
            a3["path"] = tmpEmpty.string();
            a3["content"] = "";
            CLF::CLFCore::CLFToolCall c3;
            c3.m_id = "call-ui-diff-empty"; c3.m_name = "write_file"; c3.m_arguments = a3.dump();
            (void)h.execute({c3});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success);
                expect(m.m_operation == std::string("create"));
                expect(m.m_path == tmpEmpty.string());
                expect(m.m_diffAdded == 0);
                expect(m.m_diffRemoved == 0);
                expect(m.m_diffHunks == 0);
                expect(m.m_diffLines.empty());
                expect(m.m_diffFullLines.empty());
            }
            fs::remove(tmpEmpty, ec);
        }

        // 210行新建→CLFDiff截断：m_diffFullLines仍保留后端retained(≤200渲染行)，
        // 不再是32行显示裁剪预览；m_diffTruncated=true，UI不得显示精确计数。
        {
            const fs::path tmpBig = tmp.string() + ".big";
            fs::remove(tmpBig, ec);
            std::string bigContent;
            for (int i = 1; i <= 210; ++i) {
                std::string num = std::to_string(i);
                while (num.size() < 3) num = "0" + num;
                bigContent += "TRUNC-" + num + "\n";
            }
            finished.clear();
            nlohmann::json a4;
            a4["path"] = tmpBig.string();
            a4["content"] = bigContent;
            CLF::CLFCore::CLFToolCall c4;
            c4.m_id = "call-ui-diff-trunc"; c4.m_name = "write_file"; c4.m_arguments = a4.dump();
            (void)h.execute({c4});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success);
                expect(m.m_operation == std::string("create"));
                expect(m.m_diffTruncated);
                expect(m.m_diffFullLines.size() > m.m_diffLines.size());
                expect(m.m_diffFullLines.size() >= 200_ul);
                expect(m.m_diffFullLineStyles.size() == m.m_diffFullLines.size());
                bool saw200 = false;
                for (const auto& line : m.m_diffFullLines) {
                    if (line.find("TRUNC-200") != std::string::npos) saw200 = true;
                }
                expect(saw200);
            }
            fs::remove(tmpBig, ec);
        }

        // >3000源行→CLFDiff在分配前直接truncated且diffLines为空；buildDiffLines仍产出
        // 后端原因摘要行，finalize必须把它放进m_diffLines/m_diffFullLines供UI标截断。
        {
            const fs::path tmpHuge = tmp.string() + ".huge";
            fs::remove(tmpHuge, ec);
            std::string hugeContent;
            for (int i = 0; i < 3001; ++i) hugeContent += "L\n";
            finished.clear();
            nlohmann::json a5;
            a5["path"] = tmpHuge.string();
            a5["content"] = hugeContent;
            CLF::CLFCore::CLFToolCall c5;
            c5.m_id = "call-ui-diff-huge"; c5.m_name = "write_file"; c5.m_arguments = a5.dump();
            (void)h.execute({c5});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success);
                expect(m.m_diffTruncated);
                expect(m.m_diffAdded == 0 && m.m_diffRemoved == 0);
                expect(!m.m_factsComplete);   // 截断的域统计不完整
                expect(!m.m_diffLines.empty());
                expect(!m.m_diffFullLines.empty());
                bool sawReason = false;
                for (const auto& line : m.m_diffLines) {
                    if (line.find("3000") != std::string::npos) sawReason = true;
                }
                expect(sawReason);
            }
            fs::remove(tmpHuge, ec);
        }
        sub.unsubscribe();
        fs::remove(tmp, ec);
    };

    "UI-WARN typed warnings：危险命令/POST 的 prepare warning 进 ToolFinished.m_toolOutcome.m_warnings，成功后仍可显示且 legacy warningText 不丢"_test = [] {
        std::vector<CLFTool> tools;
        CLFTool cmd;
        cmd.m_name = "execute_command";
        cmd.m_risk = CLF::CLFCore::CLFToolRisk::Command;
        cmd.m_handler = [](const std::string&) {
            return std::string(R"({"stdout":"ok","stderr":"","exitCode":0})");
        };
        tools.push_back(cmd);
        CLFTool web;
        web.m_name = "web_fetch";
        web.m_risk = CLF::CLFCore::CLFToolRisk::Read;
        web.m_isRead = true;
        web.m_handler = [](const std::string&) {
            return std::string(R"({"success":true,"status":200,"body":"ok"})");
        };
        tools.push_back(web);

        MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
        auto h = makeExecutor(tools, out, thinkingSec, stats);
        std::vector<CLF::CLFTypes::CLFAgentEvent> finished;
        auto sub = h.bus.subscribe([&](const CLF::CLFTypes::CLFAgentEvent& ev) {
            if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) finished.push_back(ev);
        }, CLF::CLFTypes::ChannelPolicy::Lossless);

        {
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-warn-danger"; call.m_name = "execute_command";
            call.m_arguments = R"({"command":"rm -rf /"})";
            (void)h.execute({call});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_warnings.size() == 1_ul);
                if (!m.m_warnings.empty()) {
                    expect(m.m_warnings[0].m_code == std::string("dangerous_command"));
                    expect(m.m_warnings[0].m_needsConfirm);
                    expect(m.m_warnings[0].m_text.find("危险命令") != std::string::npos);
                }
                expect(finished[0].m_warningText.find("危险命令") != std::string::npos);
                expect(m.m_factsComplete);   // execute_command stdout/stderr 行数齐全
            }
        }
        {
            finished.clear();
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-warn-post"; call.m_name = "web_fetch";
            call.m_arguments = R"({"url":"https://example.test/x","method":"POST"})";
            (void)h.execute({call});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_warnings.size() == 1_ul);
                if (!m.m_warnings.empty()) {
                    expect(m.m_warnings[0].m_code == std::string("web_post_side_effect"));
                    expect(m.m_warnings[0].m_needsConfirm);
                    expect(m.m_warnings[0].m_text.find("POST") != std::string::npos);
                }
                expect(finished[0].m_warningText.find("POST") != std::string::npos);
                expect(m.m_factsComplete);   // web_fetch 成功响应事实齐全
            }
        }
        sub.unsubscribe();
    };

    "UI-FACTS run_command_background：成功启动JSON→m_bgLaunchKnown/taskId/content，不清空/不改模型result；失败不造"_test = [] {
        const std::string okJson =
            R"json({"content":"started background command job-test-1 (cmd /c echo ok)","success":true,"taskId":"job-test-1"})json";
        std::vector<CLFTool> tools;
        CLFTool bg;
        bg.m_name = "run_command_background";
        bg.m_risk = CLF::CLFCore::CLFToolRisk::Command;
        bg.m_handler = [okJson](const std::string& args) {
            return args.find("fail-case") != std::string::npos
                ? std::string(R"({"success":false,"error":"boom"})") : okJson;
        };
        tools.push_back(bg);
        MockOutput out; std::atomic<int> thinkingSec{5}; CLF::CLFCore::ToolStats stats;
        auto h = makeExecutor(tools, out, thinkingSec, stats);
        std::vector<CLF::CLFTypes::CLFAgentEvent> finished;
        auto sub = h.bus.subscribe([&](const CLF::CLFTypes::CLFAgentEvent& ev) {
            if (ev.m_type == CLF::CLFTypes::CLFEventType::ToolFinished) finished.push_back(ev);
        }, CLF::CLFTypes::ChannelPolicy::Lossless);
        {
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-bg-ok"; call.m_name = "run_command_background";
            call.m_arguments = R"({"command":"cmd /c echo ok","cwd":"src"})";
            const auto results = h.execute({call});
            expect(results.size() == 1_ul && results[0].m_content == okJson);
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(m.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success);
                expect(m.m_bgLaunchKnown);
                expect(m.m_bgTaskId == std::string("job-test-1"));
                expect(m.m_bgContent.find("started background command job-test-1") != std::string::npos);
            }
        }
        {
            finished.clear();
            CLF::CLFCore::CLFToolCall call;
            call.m_id = "call-bg-fail"; call.m_name = "run_command_background";
            call.m_arguments = R"({"command":"fail-case"})";
            (void)h.execute({call});
            expect(finished.size() == 1_ul && finished[0].m_toolOutcome.has_value());
            if (!finished.empty() && finished[0].m_toolOutcome) {
                const auto& m = *finished[0].m_toolOutcome;
                expect(!m.m_bgLaunchKnown);
                expect(m.m_bgTaskId.empty());
                expect(m.m_bgContent.empty());
            }
        }
        sub.unsubscribe();
    };
};

int main() {}
