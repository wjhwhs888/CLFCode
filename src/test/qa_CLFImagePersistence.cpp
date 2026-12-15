// qa_CLFImagePersistence.cpp — 多模态 v2.4 §4.6 / M4：图片引用落库与重放

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionFileCtx.hpp"
#include "CLFCore/CLFSessionReplayer.hpp"
#include "CLFCore/CLFSessionWriter.hpp"
#include "CLFTypes/CLFEventBus.hpp"
#include "CLFTypes/CLFEvents.hpp"

using namespace boost::ut;
using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFCore::CLFImageRef;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFMessageCodec;
using CLF::CLFCore::CLFSessionFileCtx;
using CLF::CLFCore::CLFSessionReplayer;
using CLF::CLFCore::CLFSessionWriter;
using CLF::CLFTypes::CLFEventBus;
using CLF::CLFTypes::CLFEventType;
using CLF::CLFTypes::ChannelPolicy;

namespace {

CLFImageRef imageRef(const std::string& path, const std::string& source) {
    CLFImageRef ref;
    ref.m_path = path;
    ref.m_mimeType = "image/png";
    ref.m_sizeBytes = 12345;
    ref.m_source = source;
    ref.m_cuaCaptureTag.m_generation = 77;
    ref.m_cuaCaptureTag.m_captureSeq = 88;
    return ref;
}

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

} // anonymous namespace

suite qa_CLFImagePersistence = [] {
    "C1/C2 turn 行只写四持久字段；往返后 transient tag 恒零；老文件无 images 兼容"_test = [] {
        CLFMessage tool;
        tool.m_role = "tool";
        tool.m_toolCallId = "call_img";
        tool.m_name = "read_file";
        tool.m_content = "[图片: pic.png]";
        tool.m_images.push_back(imageRef("pic.png", "tool:computer_screenshot"));
        const std::string line = CLFMessageCodec::serializeTurnLine({tool}, "t0", nullptr, "turn-x");
        const auto obj = nlohmann::json::parse(line);
        const auto& img = obj["messages"][0]["images"][0];
        expect(img["path"] == "pic.png");
        expect(img["mime"] == "image/png");
        expect(img["size"] == 12345u);
        expect(img["source"] == "tool:computer_screenshot");
        expect(img.size() == 4u);   // 仅 path/mime/size/source，无 captureTag/seq
        expect(line.find("captureTag") == std::string::npos);
        expect(line.find("captureSeq") == std::string::npos);
        expect(line.find("77") == std::string::npos);
        expect(line.find("88") == std::string::npos);

        std::vector<CLFMessage> parsed;
        expect(CLFMessageCodec::parseTurnLine(obj, parsed));
        expect(parsed.size() == 1u);
        expect(parsed[0].m_images.size() == 1u);
        expect(parsed[0].m_images[0].m_path == std::string("pic.png"));
        expect(parsed[0].m_images[0].m_mimeType == std::string("image/png"));
        expect(parsed[0].m_images[0].m_sizeBytes == 12345u);
        expect(parsed[0].m_images[0].m_source == std::string("tool:computer_screenshot"));
        expect(parsed[0].m_images[0].m_cuaCaptureTag.m_generation == 0u);
        expect(parsed[0].m_images[0].m_cuaCaptureTag.m_captureSeq == 0u);

        // 旧文件（无 images 字段）照常解析。
        CLFMessage plain;
        plain.m_role = "tool";
        plain.m_content = "old";
        const auto oldObj = nlohmann::json::parse(
            CLFMessageCodec::serializeTurnLine({plain}, "t0"));
        expect(!oldObj["messages"][0].contains("images"));
        std::vector<CLFMessage> oldParsed;
        expect(CLFMessageCodec::parseTurnLine(oldObj, oldParsed));
        expect(oldParsed[0].m_images.empty());
    };

    "C2/C3/R1 event_log 与 turn 同时落库 images；replayer 以 event_log 权威重放一次且 tag 归零"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_qa_img_persist_");
        CLFSessionFileCtx ctx;
        ctx.setHistoryDir(dir.string());
        const std::string path = ctx.beginSessionFile("图片持久化", "test-model", {});
        CLFEventBus bus(false);
        CLFSessionWriter writer(&bus, [&ctx] { return ctx.getActiveSessionFile(); },
                                /*startThread=*/false);

        CLFAgentEvent started;
        started.m_type = CLFEventType::TurnStarted;
        started.m_turnId = "turn-1";
        started.m_text = "看图";
        bus.publish(started);

        CLFAgentEvent toolEv;
        toolEv.m_type = CLFEventType::ToolFinished;
        toolEv.m_turnId = "turn-1";
        toolEv.m_callId = "call_img";
        toolEv.m_name = "read_file";
        toolEv.m_ok = true;
        toolEv.m_summary = "[图片: persisted.png]";
        toolEv.m_arguments = R"({"path":"persisted.png"})";
        toolEv.m_seq = 1;
        toolEv.m_images.push_back(imageRef("persisted.png", "tool:read_file"));
        bus.publish(toolEv);

        CLFAgentEvent finished;
        finished.m_type = CLFEventType::TurnFinished;
        finished.m_turnId = "turn-1";
        finished.m_text = "看到了";
        finished.m_workedSec = 1;
        bus.publish(finished);

        bus.drainAll();
        expect(writer.pumpOnce() == 3u);
        const auto lines = readLines(path);
        expect(lines.size() == 3u);   // header + turn + event_log
        const auto& turnMsgImages = lines[1]["messages"][2]["images"];
        expect(turnMsgImages.size() == 1u);
        expect(turnMsgImages[0]["path"] == "persisted.png");
        expect(turnMsgImages[0].size() == 4u);
        const auto& eventImages = lines[2]["images"];
        expect(lines[2]["type"] == "event_log");
        expect(eventImages.size() == 1u);
        expect(eventImages[0]["path"] == "persisted.png");
        expect(eventImages[0]["mime"] == "image/png");
        expect(eventImages[0]["size"] == 12345u);
        expect(eventImages[0]["source"] == "tool:read_file");
        expect(eventImages[0].size() == 4u);
        expect(lines[1].dump().find("captureTag") == std::string::npos);
        expect(lines[2].dump().find("captureTag") == std::string::npos);

        CLFEventBus replayBus(false);
        std::vector<CLFAgentEvent> events;
        auto sub = replayBus.subscribe([&](const CLFAgentEvent& ev) {
            events.push_back(ev);
        }, ChannelPolicy::Lossless);
        const size_t count = CLFSessionReplayer::replay(path, &replayBus);
        replayBus.drainAll();
        sub.unsubscribe();
        expect(count > 0u);
        int traces = 0;
        for (const auto& ev : events) {
            if (ev.m_type != CLFEventType::HistoryToolTrace) continue;
            ++traces;
            expect(ev.m_callId == std::string("call_img"));
            expect(ev.m_images.size() == 1u);
            expect(ev.m_images[0].m_path == std::string("persisted.png"));
            expect(ev.m_images[0].m_source == std::string("tool:read_file"));
            expect(ev.m_images[0].m_sizeBytes == 12345u);
            expect(ev.m_images[0].m_cuaCaptureTag.m_generation == 0u);
            expect(ev.m_images[0].m_cuaCaptureTag.m_captureSeq == 0u);
        }
        expect(traces == 1);   // 新文件只由 event_log 重放，不因 turn 行重复
    };

    "R3 老文件无 event_log：由 turn 行 tool 消息兜底恢复 images（tag 零）"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_qa_img_old_");
        const std::string path = dir.string() + "/old.jsonl";
        CLFMessage tool;
        tool.m_role = "tool";
        tool.m_toolCallId = "old_call";
        tool.m_name = "read_file";
        tool.m_content = "old image";
        CLFImageRef ref = imageRef("old.png", "tool:read_file");
        ref.m_cuaCaptureTag.m_generation = 0;
        ref.m_cuaCaptureTag.m_captureSeq = 0;
        tool.m_images.push_back(ref);
        {
            std::ofstream f(path, std::ios::binary | std::ios::trunc);
            f << CLFMessageCodec::serializeTurnLine({tool}, "t0", nullptr, "turn-old") << "\n";
        }
        CLFEventBus bus(false);
        std::vector<CLFAgentEvent> events;
        auto sub = bus.subscribe([&](const CLFAgentEvent& ev) { events.push_back(ev); },
                                 ChannelPolicy::Lossless);
        CLFSessionReplayer::replay(path, &bus);
        bus.drainAll();
        sub.unsubscribe();
        int traces = 0;
        for (const auto& ev : events) {
            if (ev.m_type == CLFEventType::HistoryToolTrace) {
                ++traces;
                expect(ev.m_images.size() == 1u);
                expect(ev.m_images[0].m_path == std::string("old.png"));
                expect(ev.m_images[0].m_cuaCaptureTag.m_generation == 0u);
            }
        }
        expect(traces == 1);
    };
};

int main() {}
