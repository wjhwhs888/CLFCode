// qa_CLFProtocolAdapter.cpp — 协议适配器单元测试
// 覆盖：4 种角色消息序列化、tools 构建、响应解析、畸形 JSON 防御

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"
#include "CLFCore/CLFProtocolAdapter.hpp"
#include "CLFTypes/CLFTypes.hpp" // CLFTool / CLFAgentConfig

#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>

using namespace boost::ut;
using json = nlohmann::json;
using CLF::CLFCore::CLFProtocolAdapter;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFToolCall;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFCore::CLFImageInput;
using CLF::CLFCore::CLFImageRef;

const boost::ut::suite<"CLFProtocolAdapter"> tests = [] {
    "T10 同步响应 usage 解析"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 50, "total_tokens": 150}
        })");
        expect(parsed.m_usagePrompt == 100);
        expect(parsed.m_usageCompletion == 50);
        expect(parsed.m_usageTotal == 150);
    };

    "T10 usage 缺失：保持 0（不估猜）"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }]
        })");
        expect(parsed.m_usageTotal == 0);
        expect(parsed.m_usageCacheHit == 0);
        expect(!parsed.m_hasCacheField);
    };

    "T10c2 usage 有但无缓存字段（第三方 provider）：标志 false——区分无法统计与零命中"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110}
        })");
        expect(parsed.m_usageTotal == 110);
        expect(!parsed.m_hasCacheField);
    };

    "T10c2 缓存命中-DeepSeek 原生拼写"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110,
                      "prompt_cache_hit_tokens": 80}
        })");
        expect(parsed.m_usageCacheHit == 80);
        expect(parsed.m_hasCacheField);
    };

    "T10c2 缓存命中-OpenAI 兼容拼写（双拼写）"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse(R"({
            "choices": [{
                "message": {"role": "assistant", "content": "hi"},
                "finish_reason": "stop"
            }],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110,
                      "prompt_tokens_details": {"cached_tokens": 80}}
        })");
        expect(parsed.m_usageCacheHit == 80);
        expect(parsed.m_hasCacheField);
    };

    "T10 流式请求携带 stream_options.include_usage"_test = [] {
        CLFProtocolAdapter adapter;
        CLFAgentConfig config;
        config.m_stream = true;
        std::vector<CLFMessage> msgs;
        msgs.push_back({"user", "hi"});
        auto body = json::parse(adapter.buildChatRequest(msgs, {}, config));
        expect(body["stream_options"]["include_usage"] == true);
    };

    "请求体包含 model/messages/stream 核心字段"_test = [] {
        CLFProtocolAdapter adapter;
        CLFAgentConfig config;
        std::vector<CLFMessage> msgs;
        msgs.push_back({"user", "hello"});

        auto body = json::parse(adapter.buildChatRequest(msgs, {}, config));
        expect(body["model"] == config.m_modelName);
        expect(body["stream"] == config.m_stream);
        expect(body["messages"].size() == 1);
        expect(body["messages"][0]["role"] == "user");
        expect(body["messages"][0]["content"] == "hello");
    };

    "注册工具时请求体带 tools 数组 + tool_choice=auto"_test = [] {
        CLFProtocolAdapter adapter;
        CLFAgentConfig config;
        std::vector<CLFMessage> msgs;
        msgs.push_back({"user", "hi"});

        CLFTool tool;
        tool.m_name        = "get_time";
        tool.m_description = "get current time";
        tool.m_parametersSchema = R"({"type":"object","properties":{},"required":[]})";
        tool.m_handler = [](const std::string&) { return std::string(); };

        auto body = json::parse(adapter.buildChatRequest(msgs, {tool}, config));
        expect(body.contains("tools"));
        expect(body["tools"][0]["type"] == "function");
        expect(body["tools"][0]["function"]["name"] == "get_time");
        expect(body["tool_choice"] == "auto");
    };

    "assistant 含 tool_calls 消息序列化（content=null）"_test = [] {
        CLFProtocolAdapter adapter;
        CLFAgentConfig config;
        std::vector<CLFMessage> msgs;
        CLFMessage assistant;
        assistant.m_role = "assistant";
        CLFToolCall tc;
        tc.m_id        = "call_1";
        tc.m_name      = "get_time";
        tc.m_arguments = R"({})";
        assistant.m_toolCalls.push_back(tc);
        msgs.push_back(assistant);

        auto body = json::parse(adapter.buildChatRequest(msgs, {}, config));
        auto& m = body["messages"][0];
        expect(m["role"] == "assistant");
        expect(m["content"].is_null());
        expect(m["tool_calls"][0]["id"] == "call_1");
        expect(m["tool_calls"][0]["function"]["name"] == "get_time");
        expect(m["tool_calls"][0]["function"]["arguments"] == "{}");
    };

    "tool 角色消息序列化（tool_call_id + name + content）"_test = [] {
        CLFProtocolAdapter adapter;
        CLFAgentConfig config;
        std::vector<CLFMessage> msgs;
        CLFMessage tool;
        tool.m_role       = "tool";
        tool.m_toolCallId = "call_1";
        tool.m_name       = "get_time";
        tool.m_content    = "12:00";
        msgs.push_back(tool);

        auto body = json::parse(adapter.buildChatRequest(msgs, {}, config));
        auto& m = body["messages"][0];
        expect(m["role"] == "tool");
        expect(m["tool_call_id"] == "call_1");
        expect(m["name"] == "get_time");
        expect(m["content"] == "12:00");
    };

    "响应解析：纯文本 + finish_reason=stop"_test = [] {
        CLFProtocolAdapter adapter;
        std::string response = R"({
            "choices": [{
                "message": {"role": "assistant", "content": "你好"},
                "finish_reason": "stop"
            }]
        })";
        auto parsed = adapter.parseAssistantResponse(response);
        expect(parsed.m_content == "你好");
        expect(parsed.m_finishReason == "stop");
        expect(!CLFProtocolAdapter::hasToolCalls(parsed));
        expect(CLFProtocolAdapter::isValidFinish(parsed));
    };

    "响应解析：tool_calls 数组提取"_test = [] {
        CLFProtocolAdapter adapter;
        std::string response = R"({
            "choices": [{
                "message": {
                    "role": "assistant",
                    "content": null,
                    "tool_calls": [{
                        "id": "call_x",
                        "type": "function",
                        "function": {"name": "read_file", "arguments": "{\"path\":\"a.txt\"}"}
                    }]
                },
                "finish_reason": "tool_calls"
            }]
        })";
        auto parsed = adapter.parseAssistantResponse(response);
        expect(CLFProtocolAdapter::hasToolCalls(parsed));
        expect(parsed.m_toolCalls.size() == 1);
        expect(parsed.m_toolCalls[0].m_id == "call_x");
        expect(parsed.m_toolCalls[0].m_name == "read_file");
        expect(parsed.m_toolCalls[0].m_arguments == "{\"path\":\"a.txt\"}");
        expect(CLFProtocolAdapter::isValidFinish(parsed)); // tool_calls 也是有效结束
    };

    "响应解析：畸形 JSON 不崩溃，返回 error 标记"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse("<<<not json>>>");
        expect(parsed.m_finishReason == "error");
        expect(parsed.m_content.find("[Error]") != std::string::npos);
    };

    "响应解析：空 choices 数组防御"_test = [] {
        CLFProtocolAdapter adapter;
        auto parsed = adapter.parseAssistantResponse(R"({"choices": []})");
        expect(parsed.m_finishReason == "error");
    };

    "非法 Schema 不崩溃（降级为空对象）"_test = [] {
        CLFProtocolAdapter adapter;
        CLFAgentConfig config;
        std::vector<CLFMessage> msgs;
        msgs.push_back({"user", "hi"});

        CLFTool tool;
        tool.m_name = "bad";
        tool.m_parametersSchema = "not-a-json{{{";
        tool.m_handler = [](const std::string&) { return std::string(); };

        auto body = json::parse(adapter.buildChatRequest(msgs, {tool}, config));
        expect(body["tools"][0]["function"]["parameters"].is_object());
    };

    "S3-2 include_usage 仅 deepseek provider 发送（2026-09-02）"_test = [] {
        CLFProtocolAdapter adapter;

        // deepseek host（含子域与端口）→ 发送 include_usage
        CLFAgentConfig deepseekConfig;
        deepseekConfig.m_apiBaseUrl = "https://api.deepseek.com/v1";
        deepseekConfig.m_stream     = true;
        auto body1 = json::parse(adapter.buildChatRequest({}, {}, deepseekConfig));
        expect(body1.contains("stream_options"));
        expect(body1["stream_options"]["include_usage"] == true);

        // 其他 provider → 不发送（防误发；usage 缺失由 R3 保持 0 预期降级）
        CLFAgentConfig otherConfig;
        otherConfig.m_apiBaseUrl = "https://api.example.com/v1";
        otherConfig.m_stream     = true;
        auto body2 = json::parse(adapter.buildChatRequest({}, {}, otherConfig));
        expect(!body2.contains("stream_options"));

        // 非流式 → 从不发送
        CLFAgentConfig nonStreamConfig;
        nonStreamConfig.m_apiBaseUrl = "https://api.deepseek.com";
        nonStreamConfig.m_stream     = false;
        auto body3 = json::parse(adapter.buildChatRequest({}, {}, nonStreamConfig));
        expect(!body3.contains("stream_options"));
    };

    // ========== v2.4 §4.4 / M3：图片协议序列化 P1-P8（子集） ==========

    auto writePng = [](const std::string& path, const std::string& payload = "IMG") {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        const std::string bytes = std::string("\x89PNG\r\n\x1a\n", 8) + payload;
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return bytes;
    };
    auto makeRef = [](const std::string& path, const std::string& source) {
        CLFImageRef ref;
        ref.m_path = path;
        ref.m_mimeType = "image/png";
        std::error_code ec;
        ref.m_sizeBytes = std::filesystem::file_size(std::filesystem::path(path), ec);
        ref.m_source = source;
        return ref;
    };

    "P1 user 带图 → content 数组 [text,image_url(data:...)] + manifest"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p1_");
        const std::string path = dir.string() + "/u.png";
        const std::string bytes = writePng(path);
        CLFMessage user;
        user.m_role = "user";
        user.m_content = "用户原文";
        user.m_images.push_back(makeRef(path, "tool:read_file"));
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest({user}, {}, CLFAgentConfig{});
        const auto body = json::parse(build.m_body);
        const auto& m = body["messages"][0];
        expect(m["role"] == "user");
        expect(m["content"].is_array());
        expect(m["content"].size() == 2u);
        expect(m["content"][0]["type"] == "text");
        expect(m["content"][0]["text"] == "用户原文");
        expect(m["content"][1]["type"] == "image_url");
        expect(m["content"][1]["image_url"]["url"] ==
               "data:image/png;base64," + CLFImageInput::encodeBase64(bytes));
        expect(build.m_manifest.m_items.size() == 1u);
        expect(build.m_manifest.m_items[0].m_ref.m_path == path);
        expect(build.m_manifest.m_items[0].m_toolCallId.empty());
        expect(build.m_manifest.m_items[0].m_captureTag.m_generation == 0u);
    };

    "P2 单 tool 带图 → tool 文本后追加一条 user 聚合图消息 + manifest.toolCallId"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p2_");
        const std::string path = dir.string() + "/t.png";
        (void)writePng(path);
        CLFMessage toolMsg;
        toolMsg.m_role = "tool";
        toolMsg.m_toolCallId = "call_1";
        toolMsg.m_name = "read_file";
        toolMsg.m_content = "{\"success\":true,\"content\":\"[图片: ...]\"}";
        CLFImageRef ref = makeRef(path, "tool:read_file");
        ref.m_cuaCaptureTag.m_generation = 9;
        ref.m_cuaCaptureTag.m_captureSeq = 5;
        toolMsg.m_images.push_back(ref);
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest({toolMsg}, {}, CLFAgentConfig{});
        const auto body = json::parse(build.m_body);
        expect(body["messages"].size() == 2u);
        expect(body["messages"][0]["role"] == "tool");
        expect(body["messages"][0]["content"].is_string());
        expect(!body["messages"][0].contains("images"));
        const auto& agg = body["messages"][1];
        expect(agg["role"] == "user");
        expect(agg["content"].is_array() && agg["content"].size() == 2u);
        const std::string heading = agg["content"][0]["text"];
        expect(heading.find("Attached image(s) from tool results:") == 0u);
        expect(heading.find("- " + path) != std::string::npos);
        expect(agg["content"][1]["type"] == "image_url");
        expect(build.m_manifest.m_items.size() == 1u);
        expect(build.m_manifest.m_items[0].m_toolCallId == std::string("call_1"));
        expect(build.m_manifest.m_items[0].m_captureTag.m_generation == 9u);
        expect(build.m_manifest.m_items[0].m_captureTag.m_captureSeq == 5u);
        expect(build.m_body.find("captureSeq") == std::string::npos);
    };

    "P3 textOnly 历史策略 → 不展开图片块，只留占位文本 + manifest 空"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p3_");
        const std::string path = dir.string() + "/v.png";
        (void)writePng(path);
        CLFMessage toolMsg;
        toolMsg.m_role = "tool";
        toolMsg.m_toolCallId = "call_v";
        toolMsg.m_name = "read_file";
        toolMsg.m_content = "{\"success\":true,\"content\":\"图\"}";
        toolMsg.m_images.push_back(makeRef(path, "tool:read_file"));
        std::vector<CLFMessage> msgs{toolMsg};
        CLFImageInput::applyHistoryPolicy(msgs, 3, true);
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest(msgs, {}, CLFAgentConfig{});
        expect(build.m_manifest.empty());
        const auto body = json::parse(build.m_body);
        expect(body["messages"].size() == 1u);   // 不再追加聚合图片消息
        expect(body["messages"][0]["role"] == "tool");
        const std::string content = body["messages"][0]["content"];
        expect(content.find("[图片已省略: 当前模型不支持图片输入]") != std::string::npos);
        expect(build.m_body.find("image_url") == std::string::npos);
    };

    "P4 读取失败 → 该图变文字块，不破坏请求、不进 manifest；成功图仍发送"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p4_");
        const std::string goodPath = dir.string() + "/good.png";
        (void)writePng(goodPath);
        CLFMessage user;
        user.m_role = "user";
        user.m_content = "看图";
        user.m_images.push_back(makeRef(goodPath, "tool:read_file"));
        CLFImageRef missing;
        missing.m_path = dir.string() + "/gone.png";
        missing.m_mimeType = "image/png";
        missing.m_sizeBytes = 99;
        missing.m_source = "tool:read_file";
        user.m_images.push_back(missing);
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest({user}, {}, CLFAgentConfig{});
        const auto body = json::parse(build.m_body);
        const auto& blocks = body["messages"][0]["content"];
        expect(blocks.size() == 3u);
        expect(blocks[0]["type"] == "text");
        expect(blocks[1]["type"] == "image_url");
        expect(blocks[2]["type"] == "text");
        const std::string failText = blocks[2]["text"];
        expect(failText.find("[图片不可用: ") == 0u);
        expect(failText.find("gone.png") != std::string::npos);
        expect(build.m_manifest.m_items.size() == 1u);
        expect(build.m_manifest.m_items[0].m_ref.m_path == goodPath);
    };

    "P5 无图片消息 → 逐字回归原 content 字符串"_test = [&] {
        CLFMessage u; u.m_role = "user"; u.m_content = "hello";
        CLFMessage a; a.m_role = "assistant"; a.m_content = "world";
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest({u, a}, {}, CLFAgentConfig{});
        const auto body = json::parse(build.m_body);
        expect(body["messages"][0]["content"] == "hello");
        expect(body["messages"][1]["content"] == "world");
        expect(build.m_manifest.empty());
    };

    "P6 同批 3 个 tool 图 → 3 条 tool 连续后只 1 条聚合 user（3 个 image_url）"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p6_");
        const std::string path = dir.string() + "/r.png";
        (void)writePng(path);
        std::vector<CLFMessage> msgs;
        for (int k = 0; k < 3; ++k) {
            CLFMessage toolMsg;
            toolMsg.m_role = "tool";
            toolMsg.m_toolCallId = "call_" + std::to_string(k);
            toolMsg.m_name = "read_file";
            toolMsg.m_content = "{\"success\":true,\"content\":\"text\"}";
            toolMsg.m_images.push_back(makeRef(path, "tool:read_file"));
            msgs.push_back(toolMsg);
        }
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest(msgs, {}, CLFAgentConfig{});
        const auto body = json::parse(build.m_body);
        expect(body["messages"].size() == 4u);
        expect(body["messages"][0]["role"] == "tool");
        expect(body["messages"][1]["role"] == "tool");
        expect(body["messages"][2]["role"] == "tool");
        const auto& agg = body["messages"][3];
        expect(agg["role"] == "user");
        expect(agg["content"].size() == 4u);   // 1 text + 3 image_url
        expect(agg["content"][0]["text"].get<std::string>().find("Attached image(s)") == 0u);
        expect(agg["content"][1]["type"] == "image_url");
        expect(agg["content"][2]["type"] == "image_url");
        expect(agg["content"][3]["type"] == "image_url");
        expect(build.m_manifest.m_items.size() == 3u);
        expect(build.m_manifest.m_items[0].m_toolCallId == std::string("call_0"));
        expect(build.m_manifest.m_items[1].m_toolCallId == std::string("call_1"));
        expect(build.m_manifest.m_items[2].m_toolCallId == std::string("call_2"));
    };

    "P7 多轮历史各自段的 tool 图 → 每段独立聚合，不跨段合并"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p7_");
        const std::string path = dir.string() + "/m.png";
        (void)writePng(path);
        CLFMessage t1; t1.m_role = "tool"; t1.m_toolCallId = "c1"; t1.m_name = "read_file";
        t1.m_content = "one"; t1.m_images.push_back(makeRef(path, "tool:read_file"));
        CLFMessage a1; a1.m_role = "assistant"; a1.m_content = "first answer";
        CLFMessage t2; t2.m_role = "tool"; t2.m_toolCallId = "c2"; t2.m_name = "read_file";
        t2.m_content = "two"; t2.m_images.push_back(makeRef(path, "tool:read_file"));
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest({t1, a1, t2}, {}, CLFAgentConfig{});
        const auto body = json::parse(build.m_body);
        expect(body["messages"].size() == 5u);
        expect(body["messages"][1]["role"] == "user");
        expect(body["messages"][1]["content"].size() == 2u);
        expect(body["messages"][2]["role"] == "assistant");
        expect(body["messages"][4]["role"] == "user");
        expect(body["messages"][4]["content"].size() == 2u);
        expect(build.m_manifest.m_items.size() == 2u);
        expect(build.m_manifest.m_items[0].m_toolCallId == std::string("c1"));
        expect(build.m_manifest.m_items[1].m_toolCallId == std::string("c2"));
    };

    "P8 剥图（stripImages/strip 后）→ 全部图片占位，body 无 image_url、manifest 空"_test = [&] {
        CLFTest::CLFTestTempDir dir("clf_qa_proto_p8_");
        const std::string path = dir.string() + "/s.png";
        (void)writePng(path);
        CLFMessage user;
        user.m_role = "user";
        user.m_content = "hi";
        user.m_images.push_back(makeRef(path, "tool:read_file"));
        std::vector<CLFMessage> msgs{user};
        CLFImageInput::applyHistoryPolicy(msgs, 0, true);
        CLFProtocolAdapter adapter;
        const auto build = adapter.buildChatRequestWithManifest(msgs, {}, CLFAgentConfig{});
        expect(build.m_manifest.empty());
        expect(build.m_body.find("image_url") == std::string::npos);
        const auto body = json::parse(build.m_body);
        expect(body["messages"][0]["content"].is_string());
        expect(body["messages"][0]["content"].get<std::string>().find(
                   "[图片已省略: 当前模型不支持图片输入]") != std::string::npos);
    };
};

// Boost.UT：测试在静态初始化时注册，cfg 析构时自动运行并输出报告
int main() {
    return 0;
}
