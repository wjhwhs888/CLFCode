// qa_CLFImageInput.cpp — 多模态图片输入基础能力（v2.4 §4.1 / M1：I1-I8）

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "CLFTypes/CLFImageInput.hpp"
#include "CLFTypes/CLFTextUtil.hpp"

using namespace boost::ut;
using CLF::CLFCore::CLFImageInput;
using CLF::CLFCore::CLFImageRef;
using CLF::CLFCore::CLFMessage;

namespace {

namespace fs = std::filesystem;

void writeBinary(const std::string& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string pngBytes() {
    return std::string("\x89PNG\r\n\x1a\n", 8) + std::string("IHDR-data", 9);
}
std::string jpegBytes() {
    return std::string("\xFF\xD8\xFF\xE0", 4) + std::string("JFIF-data", 9);
}
std::string gifBytes() {
    return std::string("GIF89a", 6) + std::string("gif-data", 8);
}
std::string webpBytes() {
    return std::string("RIFF", 4) + std::string("\x24\x00\x00\x00", 4) +
           std::string("WEBPVP8 ", 8);
}

CLFImageRef makeRef(const std::string& path, std::uintmax_t size,
                    const std::string& mime = "image/png") {
    CLFImageRef ref;
    ref.m_path = path;
    ref.m_mimeType = mime;
    ref.m_sizeBytes = size;
    ref.m_source = "tool:read_file";
    return ref;
}

CLFMessage makeMessage(const std::string& role, const std::string& content,
                       std::vector<CLFImageRef> images = {}) {
    CLFMessage message;
    message.m_role = role;
    message.m_content = content;
    message.m_images = std::move(images);
    return message;
}

} // namespace

suite qa_CLFImageInput = [] {
    "I1 PNG/JPEG/GIF/WebP 魔数识别"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_qa_image_i1_");
        struct Case {
            const char* name;
            std::string bytes;
            const char* mime;
        };
        const std::string gif87 = std::string("GIF87a", 6) + "old";
        const Case cases[] = {
            {"a.bin", pngBytes(), "image/png"},
            {"b.bin", jpegBytes(), "image/jpeg"},
            {"c.bin", gifBytes(), "image/gif"},
            {"d.bin", gif87, "image/gif"},
            {"e.bin", webpBytes(), "image/webp"},
        };
        for (const auto& c : cases) {
            const std::string path = dir.string() + "/" + c.name;
            writeBinary(path, c.bytes);
            CLFImageRef ref;
            std::string err = "stale";
            expect(CLFImageInput::probe(path, ref, err));
            expect(err.empty());
            expect(ref.m_path == path);
            expect(ref.m_mimeType == std::string(c.mime));
            expect(ref.m_sizeBytes == c.bytes.size());
            expect(ref.m_source.empty());
            expect(ref.m_cuaCaptureTag.m_generation == 0u);
            expect(ref.m_cuaCaptureTag.m_captureSeq == 0u);
        }
    };

    "I2 扩展名与内容不一致 → 以内容为准"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_qa_image_i2_");
        const std::string disguised = dir.string() + "/actually-png.txt";
        writeBinary(disguised, pngBytes());
        CLFImageRef ref;
        std::string err;
        expect(CLFImageInput::probe(disguised, ref, err));
        expect(ref.m_mimeType == std::string("image/png"));

        const std::string textWithPngExt = dir.string() + "/plain.png";
        writeBinary(textWithPngExt, "not an image at all");
        CLFImageRef ref2;
        expect(!CLFImageInput::probe(textWithPngExt, ref2, err));
        expect(!err.empty());
        expect(ref2.m_mimeType.empty());
    };

    "I3 非图片/缺少文件 → probe 返回 false"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_qa_image_i3_");
        const std::string plain = dir.string() + "/readme.txt";
        writeBinary(plain, "hello world");
        CLFImageRef ref;
        std::string err;
        expect(!CLFImageInput::probe(plain, ref, err));
        expect(!err.empty());

        const std::string empty = dir.string() + "/empty.dat";
        writeBinary(empty, "");
        expect(!CLFImageInput::probe(empty, ref, err));

        expect(!CLFImageInput::probe(dir.string() + "/missing.png", ref, err));
        expect(!err.empty());
    };

    "I4 Base64 已知向量 + data URL 编码/缺失文件降级"_test = [] {
        const std::pair<std::string, std::string> vectors[] = {
            {"", ""},          {"f", "Zg=="},       {"fo", "Zm8="},
            {"foo", "Zm9v"},   {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="},
            {"foobar", "Zm9vYmFy"},
        };
        for (const auto& v : vectors) {
            expect(CLFImageInput::encodeBase64(v.first) == v.second);
        }
        expect(CLFImageInput::encodeBase64(std::string("\xFF\xFE\xFD", 3)) ==
               std::string("//79"));

        CLFTest::CLFTestTempDir dir("clf_qa_image_i4_");
        const std::string path = dir.string() + "/tiny.png";
        const std::string bytes = pngBytes();
        writeBinary(path, bytes);
        CLFImageRef ref;
        std::string err;
        expect(CLFImageInput::probe(path, ref, err));
        std::string url;
        expect(CLFImageInput::loadAsDataUrl(ref, url, err));
        expect(err.empty());
        expect(url == "data:image/png;base64," + CLFImageInput::encodeBase64(bytes));

        ref.m_path = dir.string() + "/gone.png";
        expect(!CLFImageInput::loadAsDataUrl(ref, url, err));
        expect(url.empty());
        expect(!err.empty());
    };

    "I5 历史裁剪：4 回合 rounds=3 → 仅最早回合清空+占位，幂等"_test = [] {
        std::vector<CLFMessage> messages;
        messages.push_back(makeMessage("user", "u1", {makeRef("r1.png", 10)}));
        messages.push_back(makeMessage("tool", "t1", {makeRef("t1.png", 10)}));
        messages.push_back(makeMessage("user", "u2", {makeRef("r2.png", 10)}));
        messages.push_back(makeMessage("user", "u3", {makeRef("r3.png", 10)}));
        messages.push_back(makeMessage("user", "u4", {makeRef("r4.png", 10)}));
        CLFImageInput::applyHistoryPolicy(messages, 3, false);

        expect(messages[0].m_images.empty());
        expect(messages[0].m_content ==
               std::string("u1\n[图片已省略: r1.png]"));
        expect(messages[1].m_images.empty());
        expect(messages[1].m_content ==
               std::string("t1\n[图片已省略: t1.png]"));
        expect(messages[2].m_images.size() == 1u);
        expect(messages[2].m_content == std::string("u2"));
        expect(messages[3].m_images.size() == 1u);
        expect(messages[4].m_images.size() == 1u);
        expect(messages[4].m_images[0].m_path == std::string("r4.png"));

        // 同一副本再次应用：已无图片可清，不重复追加占位。
        CLFImageInput::applyHistoryPolicy(messages, 3, false);
        expect(messages[0].m_content ==
               std::string("u1\n[图片已省略: r1.png]"));
        expect(messages[1].m_content ==
               std::string("t1\n[图片已省略: t1.png]"));

        // 只有 2 个 user 回合且 rounds=3：全部仍在最近窗口内，不清。
        std::vector<CLFMessage> recent;
        recent.push_back(makeMessage("user", "a", {makeRef("a.png", 10)}));
        recent.push_back(makeMessage("user", "b", {makeRef("b.png", 10)}));
        CLFImageInput::applyHistoryPolicy(recent, 3, false);
        expect(recent[0].m_images.size() == 1u);
        expect(recent[1].m_images.size() == 1u);
        expect(recent[0].m_content == std::string("a"));
    };

    "I6 textOnly=true → 全部清空，每个带图消息只追加一次固定占位"_test = [] {
        std::vector<CLFMessage> messages;
        messages.push_back(makeMessage(
            "user", "u", {makeRef("a.png", 10), makeRef("b.png", 10)}));
        messages.push_back(makeMessage("assistant", "a"));
        messages.push_back(makeMessage("tool", "t", {makeRef("c.png", 10)}));
        CLFImageInput::applyHistoryPolicy(messages, 3, true);

        const std::string marker =
            "\n[图片已省略: 当前模型不支持图片输入]";
        expect(messages[0].m_images.empty());
        expect(messages[0].m_content == "u" + marker);
        expect(messages[1].m_images.empty());
        expect(messages[1].m_content == std::string("a"));
        expect(messages[2].m_images.empty());
        expect(messages[2].m_content == "t" + marker);

        CLFImageInput::applyHistoryPolicy(messages, 3, true);
        expect(messages[0].m_content == "u" + marker);
        expect(messages[2].m_content == "t" + marker);
    };

    "I7 请求预算：5 张 → 最旧降级 1 张；总量超限同理最旧优先"_test = [] {
        std::vector<CLFMessage> messages;
        std::vector<CLFImageRef> five;
        for (int i = 1; i <= 5; ++i) {
            five.push_back(makeRef("p" + std::to_string(i) + ".png", 3));
        }
        messages.push_back(makeMessage("user", "x", five));
        CLFImageInput::applyRequestBudget(messages);
        expect(messages[0].m_images.size() == 4u);
        expect(messages[0].m_images[0].m_path == std::string("p2.png"));
        expect(messages[0].m_images[3].m_path == std::string("p5.png"));
        expect(messages[0].m_content ==
               std::string("x\n[图片已省略: p1.png]"));

        // 7 MiB raw → 每个 encoded ≈9.34 MiB（<单图10 MiB）。
        // 3 张总量 ≈28 MiB >20 MiB → 只降级最旧的 1 张，剩余 2 张在限内。
        const std::uintmax_t sevenMiB = 7ull * 1024 * 1024;
        std::vector<CLFMessage> heavy;
        heavy.push_back(makeMessage("user", "m1", {makeRef("big1.png", sevenMiB)}));
        heavy.push_back(makeMessage("user", "m2", {makeRef("big2.png", sevenMiB)}));
        heavy.push_back(makeMessage("user", "m3", {makeRef("big3.png", sevenMiB)}));
        CLFImageInput::applyRequestBudget(heavy);
        expect(heavy[0].m_images.empty());
        expect(heavy[0].m_content ==
               std::string("m1\n[图片已省略: big1.png]"));
        expect(heavy[1].m_images.size() == 1u);
        expect(heavy[2].m_images.size() == 1u);
        expect(heavy[2].m_images[0].m_path == std::string("big3.png"));
    };

    "I8 encoded 预算：20MiB 原图 → base64≈26.7MiB 被降级；raw<=10MiB 仍可能因 encoded>10MiB 降级"_test = [] {
        expect(CLFImageInput::kMaxRawImageBytes == 10ull * 1024 * 1024);
        expect(CLFImageInput::kMaxEncodedImageBytes == 10ull * 1024 * 1024);
        expect(CLFImageInput::kMaxTotalEncodedImageBytes == 20ull * 1024 * 1024);

        std::vector<CLFMessage> huge;
        huge.push_back(makeMessage("user", "h",
                                   {makeRef("20m.png", 20ull * 1024 * 1024)}));
        CLFImageInput::applyRequestBudget(huge);
        expect(huge[0].m_images.empty());
        expect(huge[0].m_content ==
               std::string("h\n[图片已省略: 20m.png]"));

        // 9 MiB raw 低于 read_file 的原始准入 10 MiB，但 encoded≈12 MiB 超单图 10 MiB。
        std::vector<CLFMessage> nine;
        nine.push_back(makeMessage("user", "ok", {makeRef("small.png", 1024 * 1024)}));
        nine.push_back(makeMessage("user", "n",
                                   {makeRef("9m.png", 9ull * 1024 * 1024)}));
        CLFImageInput::applyRequestBudget(nine);
        expect(nine[0].m_images.size() == 1u);
        expect(nine[0].m_content == std::string("ok"));
        expect(nine[1].m_images.empty());
        expect(nine[1].m_content == std::string("n\n[图片已省略: 9m.png]"));
    };

    "W1 estimateTokensForMessage：每张图 +kImageTokenEstimate(1024)"_test = [] {
        CLFMessage textOnly;
        textOnly.m_role = "user";
        textOnly.m_content = "hello";
        const int base = CLF::CLFCore::CLFTextUtil::estimateTokensForMessage(textOnly);
        CLFMessage one = textOnly;
        one.m_images.push_back(makeRef("a.png", 3));
        expect(CLF::CLFCore::CLFTextUtil::estimateTokensForMessage(one) ==
               base + CLFImageInput::kImageTokenEstimate);
        CLFMessage two = one;
        two.m_images.push_back(makeRef("b.png", 3));
        expect(CLF::CLFCore::CLFTextUtil::estimateTokensForMessage(two) ==
               base + 2 * CLFImageInput::kImageTokenEstimate);
        CLFMessage toolMsg;
        toolMsg.m_role = "tool";
        toolMsg.m_content = "tool body";
        const int toolBase = CLF::CLFCore::CLFTextUtil::estimateTokensForMessage(toolMsg);
        toolMsg.m_images.push_back(makeRef("t.png", 3));
        expect(CLF::CLFCore::CLFTextUtil::estimateTokensForMessage(toolMsg) ==
               toolBase + CLFImageInput::kImageTokenEstimate);
    };
};

int main() {}
