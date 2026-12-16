// qa_CLFMessageCodec.cpp — 会话编解码单元测试（设计 S2-6 todos 字段）
// M1: todos 序列化 / 反序列化往返
// M2: 向后兼容——旧会话文件无 todos 字段时视为空清单
// M3: 空清单不写字段，保持文件干净
// M4: 与既有字段（skills / summary）共存不互相干扰

#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFCore/CLFMessageCodec.hpp"

using namespace boost::ut;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFMessageCodec;
using CLF::CLFCore::CLFSessionSummary;
using CLF::CLFCore::CLFTodoItem;

namespace {

std::vector<CLFMessage> sampleMessages() {
    std::vector<CLFMessage> msgs;
    CLFMessage user;
    user.m_role    = "user";
    user.m_content = "hello";
    msgs.push_back(user);
    return msgs;
}

std::vector<CLFTodoItem> sampleTodos() {
    return {
        {"1", "写设计文档", "completed"},
        {"2", "实现 todo_write", "in_progress"},
        {"3", "补测试", "pending"},
    };
}

} // anonymous namespace

const boost::ut::suite<"CLFMessageCodec"> tests = [] {
    // ========== M1: 往返 ==========

    "M1 todos 序列化后可完整解析回来"_test = [] {
        const auto json = CLFMessageCodec::serialize(
            sampleMessages(), "2026-08-25", "t", {}, nullptr, sampleTodos());

        std::vector<CLFTodoItem> out;
        auto msgs = CLFMessageCodec::parseFull(json, nullptr, nullptr, nullptr,
                                               nullptr, nullptr, &out);
        expect(msgs.size() == 1_ul);
        expect(out.size() == 3_ul);
        expect(out[0].m_id == std::string("1"));
        expect(out[0].m_content == std::string("写设计文档"));
        expect(out[0].m_status == std::string("completed"));
        expect(out[1].m_status == std::string("in_progress"));
        expect(out[2].m_status == std::string("pending"));
    };

    // ========== M2: 向后兼容（关键） ==========

    // 旧版本写出的会话文件没有 todos 字段，加载必须照常成功且得到空清单，
    // 否则升级后所有历史会话都会读不出来
    "M2a 旧格式（无 todos 字段）加载为空清单且不报错"_test = [] {
        const auto legacyJson = CLFMessageCodec::serialize(
            sampleMessages(), "2026-08-25", "t");   // 不传 todos

        expect(legacyJson.find("todos") == std::string::npos);

        std::vector<CLFTodoItem> out{{"stale", "残留项", "pending"}};
        auto msgs = CLFMessageCodec::parseFull(legacyJson, nullptr, nullptr, nullptr,
                                               nullptr, nullptr, &out);
        expect(msgs.size() == 1_ul);
        expect(out.empty());   // 必须被清空，不能残留上次的内容
    };

    "M2b outTodos 传 nullptr 时正常解析（不读取该字段）"_test = [] {
        const auto json = CLFMessageCodec::serialize(
            sampleMessages(), "", "", {}, nullptr, sampleTodos());
        auto msgs = CLFMessageCodec::parseFull(json);
        expect(msgs.size() == 1_ul);
    };

    "M2c version 维持 1（新增字段不提升版本）"_test = [] {
        const auto json = CLFMessageCodec::serialize(
            sampleMessages(), "", "", {}, nullptr, sampleTodos());
        int version = 0;
        CLFMessageCodec::parseFull(json, &version);
        expect(version == 1_i);
    };

    // ========== M3: 空清单不写字段 ==========

    "M3 空 todos 不产生 todos 字段"_test = [] {
        const auto json = CLFMessageCodec::serialize(
            sampleMessages(), "", "", {}, nullptr, {});
        expect(json.find("todos") == std::string::npos);
    };

    // ========== M4: 与既有字段共存 ==========

    "M4 todos 与 skills / summary 互不干扰"_test = [] {
        CLFSessionSummary summary;
        summary.m_summary = "会话摘要文本";
        summary.m_method  = "api";
        summary.m_valid   = true;

        const std::vector<std::string> skills{"skill-a", "skill-b"};
        const auto json = CLFMessageCodec::serialize(
            sampleMessages(), "2026-08-25", "标题", skills, &summary, sampleTodos());

        std::vector<std::string> outSkills;
        CLFSessionSummary        outSummary;
        std::vector<CLFTodoItem> outTodos;
        std::string              outTitle;
        auto msgs = CLFMessageCodec::parseFull(json, nullptr, nullptr, &outTitle,
                                               &outSkills, &outSummary, &outTodos);
        expect(msgs.size() == 1_ul);
        expect(outSkills.size() == 2_ul);
        expect(outSummary.m_valid);
        expect(outSummary.m_summary == std::string("会话摘要文本"));
        expect(outTodos.size() == 3_ul);
        expect(outTitle == std::string("标题"));
    };

    "M4b 缺 content 的待办项被丢弃"_test = [] {
        std::vector<CLFTodoItem> todos{{"1", "", "pending"}, {"2", "有内容", "pending"}};
        const auto json = CLFMessageCodec::serialize(
            sampleMessages(), "", "", {}, nullptr, todos);
        std::vector<CLFTodoItem> out;
        CLFMessageCodec::parseFull(json, nullptr, nullptr, nullptr, nullptr, nullptr, &out);
        expect(out.size() == 1_ul);
        expect(out[0].m_id == std::string("2"));
    };

    // ========== L 系列：jsonl 行编解码（2026-09-02，设计-会话追加式保存.jsonl §3.2） ==========

    "L1 header 行往返"_test = [] {
        const auto line = CLFMessageCodec::serializeHeaderLine(
            "标题", "2026-08-25_09-20-53", "20260825_092053_a3f9", "deepseek-v4-flash");

        const auto obj = nlohmann::json::parse(line);
        std::string title, startedAt, sessionId, model;
        expect(CLFMessageCodec::parseHeaderLine(obj, &title, &startedAt, &sessionId, &model));
        expect(title == std::string("标题"));
        expect(startedAt == std::string("2026-08-25_09-20-53"));
        expect(sessionId == std::string("20260825_092053_a3f9"));
        expect(model == std::string("deepseek-v4-flash"));
    };

    "L2 turn 行往返（messages 全字段 + todos + ts）"_test = [] {
        CLFMessage msg;
        msg.m_role      = "assistant";
        msg.m_content    = "总结";
        msg.m_toolCallId = "call-1";
        msg.m_name      = "todo_write";
        msg.m_toolCalls.push_back({"tc-1", "todo_write", "{\"action\":\"list\"}"});
        std::vector<CLFMessage> msgs{msg};

        const auto line = CLFMessageCodec::serializeTurnLine(msgs, "2026-08-25_09-25-00", nullptr);

        const auto obj = nlohmann::json::parse(line);
        std::vector<CLFMessage> outMsgs;
        std::vector<CLFTodoItem> outTodos;
        std::string outTs;
        expect(CLFMessageCodec::parseTurnLine(obj, outMsgs, &outTodos, &outTs));
        expect(outMsgs.size() == 1_ul);
        expect(outMsgs[0].m_toolCalls.size() == 1_ul);
        expect(outMsgs[0].m_toolCalls[0].m_name == std::string("todo_write"));
        expect(outMsgs[0].m_toolCallId == std::string("call-1"));
        expect(outMsgs[0].m_name == std::string("todo_write"));
        expect(outTs == std::string("2026-08-25_09-25-00"));
        expect(outTodos.empty());   // 未带 todos 指针 → 无字段 → 空清单
    };

    "L2b S0 通知来源字段往返：subtype/taskId 仅非空时写，老字段不受影响"_test = [] {
        CLFMessage notice;
        notice.m_role = "user";
        notice.m_content = "子任务通知正文";
        notice.m_subtype = "subagent-notice";
        notice.m_taskId = "sub-1a2b3c4d";
        CLFMessage normal;
        normal.m_role = "user";
        normal.m_content = "普通用户输入";

        const auto line = CLFMessageCodec::serializeTurnLine(
            {notice, normal}, "2026-12-16_10-00-00", nullptr, "turn-77");
        const auto obj = nlohmann::json::parse(line);
        expect(obj["messages"][0]["subtype"] == "subagent-notice");
        expect(obj["messages"][0]["taskId"] == "sub-1a2b3c4d");
        expect(obj["messages"][0]["content"] == "子任务通知正文");
        expect(!obj["messages"][1].contains("subtype"));   // 空不写字段
        expect(!obj["messages"][1].contains("taskId"));

        std::vector<CLFMessage> outMsgs;
        expect(CLFMessageCodec::parseTurnLine(obj, outMsgs, nullptr, nullptr));
        expect(outMsgs.size() == 2_ul);
        expect(outMsgs[0].m_subtype == std::string("subagent-notice"));
        expect(outMsgs[0].m_taskId == std::string("sub-1a2b3c4d"));
        expect(outMsgs[1].m_subtype.empty());
        expect(outMsgs[1].m_taskId.empty());

        // 老文件无这两个字段 → 空，不报错（P2 兼容口径）
        const nlohmann::json old = nlohmann::json::parse(
            R"({"type":"turn","messages":[{"role":"user","content":"旧消息"}]})");
        std::vector<CLFMessage> oldMsgs;
        expect(CLFMessageCodec::parseTurnLine(old, oldMsgs, nullptr, nullptr));
        expect(oldMsgs.size() == 1_ul);
        expect(oldMsgs[0].m_subtype.empty());
        expect(oldMsgs[0].m_taskId.empty());
    };

    "BN-04 background-job-notice subtype/taskId 往返；不写普通消息空字段"_test = [] {
        CLFMessage notice;
        notice.m_role = "user";
        notice.m_content = "后台任务通知正文";
        notice.m_subtype = "background-job-notice";
        notice.m_taskId = "job-1a2b3c4d";
        CLFMessage normal;
        normal.m_role = "user";
        normal.m_content = "普通输入";
        const auto line = CLFMessageCodec::serializeTurnLine(
            {notice, normal}, "2026-12-16_11-00-00", nullptr, "turn-bg");
        const auto obj = nlohmann::json::parse(line);
        expect(obj["messages"][0]["subtype"] == "background-job-notice");
        expect(obj["messages"][0]["taskId"] == "job-1a2b3c4d");
        expect(!obj["messages"][1].contains("subtype"));
        expect(!obj["messages"][1].contains("taskId"));
        std::vector<CLFMessage> out;
        expect(CLFMessageCodec::parseTurnLine(obj, out, nullptr, nullptr));
        expect(out.size() == 2_ul);
        if (out.size() == 2_ul) {
            expect(out[0].m_subtype == std::string("background-job-notice"));
            expect(out[0].m_taskId == std::string("job-1a2b3c4d"));
            expect(out[1].m_subtype.empty());
            expect(out[1].m_taskId.empty());
        }
        const nlohmann::json old = nlohmann::json::parse(
            R"({"type":"turn","messages":[{"role":"user","content":"老消息"}]})");
        std::vector<CLFMessage> oldOut;
        expect(CLFMessageCodec::parseTurnLine(old, oldOut, nullptr, nullptr));
        expect(oldOut.size() == 1_ul);
        if (oldOut.size() == 1_ul) {
            expect(oldOut[0].m_subtype.empty());
            expect(oldOut[0].m_taskId.empty());
        }
    };

    "L3 turn 行带 todos 快照往返"_test = [] {
        const auto todos = sampleTodos();
        const auto line = CLFMessageCodec::serializeTurnLine(
            sampleMessages(), "2026-08-25_09-25-00", &todos);
        expect(line.find("\"todos\"") != std::string::npos);

        const auto obj = nlohmann::json::parse(line);
        std::vector<CLFMessage> outMsgs;
        std::vector<CLFTodoItem> outTodos;
        expect(CLFMessageCodec::parseTurnLine(obj, outMsgs, &outTodos));
        expect(outTodos.size() == 3_ul);
        expect(outTodos[0].m_status == std::string("completed"));
        expect(outTodos[2].m_status == std::string("pending"));
    };

    "L5 resume 400 老文件兜底：assistant 无声明 + 后跟 tool → 重建 tool_calls"_test = [] {
        // 实机实抓回归钉（2026-10-14）：writer 组装缺陷期落库的 assistant
        // 无 tool_calls——parseTurnLine 按 tool 消息重建声明（arguments "{}"）
        nlohmann::json obj = nlohmann::json::parse(R"({
            "type": "turn",
            "messages": [
                {"role": "user", "content": "跑一下"},
                {"role": "assistant", "content": "好的"},
                {"role": "tool", "tool_call_id": "call_a", "name": "echo", "content": "x"},
                {"role": "tool", "tool_call_id": "call_b", "name": "echo", "content": "y"}
            ]
        })");
        std::vector<CLFMessage> outMsgs;
        expect(CLFMessageCodec::parseTurnLine(obj, outMsgs));
        expect(outMsgs.size() == 4_ul);
        expect(outMsgs[1].m_role == std::string("assistant"));
        expect(outMsgs[1].m_toolCalls.size() == 2_ul);   // 声明重建
        expect(outMsgs[1].m_toolCalls[0].m_id == std::string("call_a"));
        expect(outMsgs[1].m_toolCalls[1].m_name == std::string("echo"));
        expect(outMsgs[1].m_toolCalls[0].m_arguments == std::string("{}"));

        // 纯文本 assistant（无 tool 跟随）不动
        nlohmann::json obj2 = nlohmann::json::parse(R"({
            "type": "turn",
            "messages": [
                {"role": "user", "content": "hi"},
                {"role": "assistant", "content": "hello"}
            ]
        })");
        std::vector<CLFMessage> out2;
        expect(CLFMessageCodec::parseTurnLine(obj2, out2));
        expect(out2.size() == 2_ul);
        expect(out2[1].m_toolCalls.empty());   // 无 tool 跟随 → 不加声明
    };

    "L4 todo_snapshot 行往返"_test = [] {
        const auto line = CLFMessageCodec::serializeTodoSnapshot(
            sampleTodos(), "2026-08-25_09-24-37");
        const auto obj = nlohmann::json::parse(line);
        std::vector<CLFTodoItem> out;
        expect(CLFMessageCodec::parseTodoSnapshotLine(obj, out));
        expect(out.size() == 3_ul);
        expect(out[1].m_status == std::string("in_progress"));
    };

    "L5 complete 行往返"_test = [] {
        const auto line = CLFMessageCodec::serializeCompleteLine(
            sampleTodos(), "2026-08-25_09-30-12");
        const auto obj = nlohmann::json::parse(line);
        std::vector<CLFTodoItem> out;
        expect(CLFMessageCodec::parseCompleteLine(obj, out));
        expect(out.size() == 3_ul);
    };

    "L6 summary 行往返（含全部可选字段）"_test = [] {
        CLFSessionSummary summary;
        summary.m_summary        = "摘要文本";
        summary.m_method         = "api";
        summary.m_currentPlan    = "计划";
        summary.m_keyDecisions   = {"决定1"};
        summary.m_filesModified  = {"a.cpp"};
        summary.m_pendingTasks   = {"待办1"};
        summary.m_valid          = true;

        const auto line = CLFMessageCodec::serializeSummaryLine(
            summary, "2026-08-25_09-28-00");
        const auto obj = nlohmann::json::parse(line);
        CLFSessionSummary out;
        expect(CLFMessageCodec::parseSummaryLine(obj, out));
        expect(out.m_valid);
        expect(out.m_summary == std::string("摘要文本"));
        expect(out.m_method == std::string("api"));
        expect(out.m_currentPlan == std::string("计划"));
        expect(out.m_keyDecisions.size() == 1_ul);
        expect(out.m_filesModified.size() == 1_ul);
        expect(out.m_pendingTasks.size() == 1_ul);
    };

    "L7 type 不匹配返回 false"_test = [] {
        const auto turnObj = nlohmann::json::parse(
            CLFMessageCodec::serializeTurnLine(sampleMessages(), "ts", nullptr));
        std::vector<CLFTodoItem> out;
        expect(!CLFMessageCodec::parseTodoSnapshotLine(turnObj, out));   // turn 行喂 snapshot 解析
        CLFSessionSummary sum;
        expect(!CLFMessageCodec::parseSummaryLine(turnObj, sum));
    };

    "L8 turn 行缺 messages 字段返回 false"_test = [] {
        const nlohmann::json obj{{"type", "turn"}, {"ts", "ts"}};
        std::vector<CLFMessage> outMsgs;
        expect(!CLFMessageCodec::parseTurnLine(obj, outMsgs));
    };

    "L9 非法 UTF-8 字节降级 replace 不丢行（2026-09-02 实机验收修复）"_test = [] {
        // 真实 API 响应偶发非法 UTF-8 字节，nlohmann dump 抛 type_error——
        // 修复前 dumpLine 返回空串 → 整条 turn 行丢失（快照在、turn 消失）
        std::vector<CLFMessage> msgs;
        CLFMessage msg;
        msg.m_role    = "assistant";
        msg.m_content = std::string("合法前文") + "\xE4\x28\xA1";   // 非法 UTF-8 序列（E4 后续字节无效）
        msgs.push_back(msg);

        const auto line = CLFMessageCodec::serializeTurnLine(msgs, "ts", nullptr);
        expect(!line.empty());   // 修复前返回空串 → 行丢失

        const auto obj = nlohmann::json::parse(line);
        std::vector<CLFMessage> out;
        expect(CLFMessageCodec::parseTurnLine(obj, out));
        expect(out.size() == 1_ul);
        expect(out[0].m_content.find("合法前文") != std::string::npos);   // 合法部分保全
    };
};

int main() {}
