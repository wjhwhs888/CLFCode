// CLFImageInput.cpp — 多模态图片输入基础能力实现（v2.4 §4.1）

#include "CLFTypes/CLFImageInput.hpp"

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <utility>

namespace CLF::CLFCore {

namespace {

namespace fs = std::filesystem;

constexpr char kBase64Alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// 一个 data:<mime>;base64, 前缀的字节数：data: + ;base64,
constexpr std::uintmax_t kDataUrlPrefixExtra = 13;

std::uintmax_t base64Length(std::uintmax_t rawBytes) {
    constexpr std::uintmax_t kMax = (std::numeric_limits<std::uintmax_t>::max)();
    if (rawBytes > kMax - 2) return kMax;
    const std::uintmax_t groups = (rawBytes + 2) / 3;
    if (groups > kMax / 4) return kMax;
    return groups * 4;
}

// applyRequestBudget 的 encoded 计量：data URL 前缀 + base64 载荷（不读文件）。
std::uintmax_t encodedSizeBytes(const CLFImageRef& ref) {
    constexpr std::uintmax_t kMax = (std::numeric_limits<std::uintmax_t>::max)();
    const std::uintmax_t prefix = kDataUrlPrefixExtra + ref.m_mimeType.size();
    const std::uintmax_t payload = base64Length(ref.m_sizeBytes);
    if (payload > kMax - prefix) return kMax;
    return prefix + payload;
}

void appendImageOmitted(CLFMessage& message, const CLFImageRef& ref) {
    message.m_content += "\n[图片已省略: " + ref.m_path + "]";
}

bool startsWith(const unsigned char* data, std::size_t size, const char* magic,
                std::size_t magicSize) {
    return size >= magicSize && std::memcmp(data, magic, magicSize) == 0;
}

} // namespace

bool CLFImageInput::probe(const std::string& pathUtf8, CLFImageRef& out,
                          std::string& error) {
    out = CLFImageRef{};
    error.clear();
    if (pathUtf8.empty()) {
        error = "empty image path";
        return false;
    }

    const fs::path path = fs::u8path(pathUtf8);
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) {
        error = "cannot stat image file: " + ec.message();
        return false;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        error = "cannot open image file";
        return false;
    }
    std::array<unsigned char, 12> head{};
    in.read(reinterpret_cast<char*>(head.data()),
            static_cast<std::streamsize>(head.size()));
    const std::streamsize got = in.gcount();
    if (got < 0 || in.bad()) {
        error = "failed to read image header";
        return false;
    }
    const std::size_t n = static_cast<std::size_t>(got);

    static constexpr char kPng[] = "\x89PNG\r\n\x1a\n";
    static constexpr char kJpeg[] = "\xFF\xD8\xFF";
    static constexpr char kGif87[] = "GIF87a";
    static constexpr char kGif89[] = "GIF89a";
    static constexpr char kRiff[] = "RIFF";
    static constexpr char kWebp[] = "WEBP";

    const char* mime = nullptr;
    if (startsWith(head.data(), n, kPng, sizeof(kPng) - 1)) {
        mime = "image/png";
    } else if (startsWith(head.data(), n, kJpeg, sizeof(kJpeg) - 1)) {
        mime = "image/jpeg";
    } else if (startsWith(head.data(), n, kGif87, sizeof(kGif87) - 1) ||
               startsWith(head.data(), n, kGif89, sizeof(kGif89) - 1)) {
        mime = "image/gif";
    } else if (n >= 12 && std::memcmp(head.data(), kRiff, 4) == 0 &&
               std::memcmp(head.data() + 8, kWebp, 4) == 0) {
        mime = "image/webp";
    }

    if (mime == nullptr) {
        error = "unsupported image signature";
        return false;
    }

    out.m_path = pathUtf8;
    out.m_mimeType = mime;
    out.m_sizeBytes = size;
    return true;
}

bool CLFImageInput::loadAsDataUrl(const CLFImageRef& ref, std::string& outDataUrl,
                                  std::string& error) {
    outDataUrl.clear();
    error.clear();
    if (ref.m_mimeType.rfind("image/", 0) != 0) {
        error = "invalid image mime type";
        return false;
    }
    std::ifstream in(fs::u8path(ref.m_path), std::ios::binary);
    if (!in.is_open()) {
        error = "cannot open image file";
        return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
    if (in.bad()) {
        error = "failed to read image file";
        return false;
    }

    outDataUrl.reserve(13 + ref.m_mimeType.size() + base64Length(bytes.size()));
    outDataUrl = "data:";
    outDataUrl += ref.m_mimeType;
    outDataUrl += ";base64,";
    outDataUrl += encodeBase64(bytes);
    return true;
}

std::string CLFImageInput::encodeBase64(const std::string& bytes) {
    std::string out;
    out.reserve(static_cast<std::size_t>(base64Length(bytes.size())));
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    const std::size_t size = bytes.size();
    std::size_t i = 0;
    while (i + 3 <= size) {
        const unsigned int value = (static_cast<unsigned int>(data[i]) << 16) |
                                   (static_cast<unsigned int>(data[i + 1]) << 8) |
                                   static_cast<unsigned int>(data[i + 2]);
        out += kBase64Alphabet[(value >> 18) & 0x3F];
        out += kBase64Alphabet[(value >> 12) & 0x3F];
        out += kBase64Alphabet[(value >> 6) & 0x3F];
        out += kBase64Alphabet[value & 0x3F];
        i += 3;
    }
    const std::size_t remaining = size - i;
    if (remaining == 1) {
        const unsigned int value = static_cast<unsigned int>(data[i]) << 16;
        out += kBase64Alphabet[(value >> 18) & 0x3F];
        out += kBase64Alphabet[(value >> 12) & 0x3F];
        out += "==";
    } else if (remaining == 2) {
        const unsigned int value = (static_cast<unsigned int>(data[i]) << 16) |
                                   (static_cast<unsigned int>(data[i + 1]) << 8);
        out += kBase64Alphabet[(value >> 18) & 0x3F];
        out += kBase64Alphabet[(value >> 12) & 0x3F];
        out += kBase64Alphabet[(value >> 6) & 0x3F];
        out += '=';
    }
    return out;
}

void CLFImageInput::applyHistoryPolicy(std::vector<CLFMessage>& messages, int rounds,
                                       bool textOnly) {
    if (textOnly) {
        for (auto& message : messages) {
            if (message.m_images.empty()) continue;
            message.m_images.clear();
            message.m_content += "\n[图片已省略: 当前模型不支持图片输入]";
        }
        return;
    }

    std::size_t cut = 0;
    if (rounds <= 0) {
        cut = messages.size();
    } else {
        int seenUsers = 0;
        for (std::size_t i = messages.size(); i > 0; --i) {
            if (messages[i - 1].m_role != "user") continue;
            ++seenUsers;
            if (seenUsers == rounds) {
                cut = i - 1;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < cut; ++i) {
        auto& message = messages[i];
        if (message.m_images.empty()) continue;
        for (const auto& image : message.m_images) {
            appendImageOmitted(message, image);
        }
        message.m_images.clear();
    }
}

void CLFImageInput::applyRequestBudget(std::vector<CLFMessage>& messages) {
    struct Occurrence {
        std::size_t messageIndex = 0;
        std::size_t imageIndex = 0;
        std::uintmax_t encodedBytes = 0;
    };

    std::vector<Occurrence> occurrences;
    std::vector<std::vector<unsigned char>> dropped(messages.size());
    for (std::size_t mi = 0; mi < messages.size(); ++mi) {
        const auto& images = messages[mi].m_images;
        dropped[mi].assign(images.size(), 0);
        for (std::size_t ii = 0; ii < images.size(); ++ii) {
            occurrences.push_back({mi, ii, encodedSizeBytes(images[ii])});
        }
    }

    std::size_t activeCount = occurrences.size();
    for (const auto& occurrence : occurrences) {
        if (occurrence.encodedBytes > kMaxEncodedImageBytes) {
            dropped[occurrence.messageIndex][occurrence.imageIndex] = 1;
            --activeCount;
        }
    }

    const auto totalEncoded = [&]() -> std::uintmax_t {
        std::uintmax_t total = 0;
        for (const auto& occurrence : occurrences) {
            if (dropped[occurrence.messageIndex][occurrence.imageIndex]) continue;
            if (total > kMaxTotalEncodedImageBytes ||
                occurrence.encodedBytes > kMaxTotalEncodedImageBytes - total) {
                return kMaxTotalEncodedImageBytes + 1;
            }
            total += occurrence.encodedBytes;
        }
        return total;
    };

    // 最旧优先降级，直到数量与 encoded 总量都满足预算。
    for (const auto& occurrence : occurrences) {
        if (dropped[occurrence.messageIndex][occurrence.imageIndex]) continue;
        if (activeCount <= kMaxImagesPerRequest &&
            totalEncoded() <= kMaxTotalEncodedImageBytes) {
            break;
        }
        dropped[occurrence.messageIndex][occurrence.imageIndex] = 1;
        --activeCount;
    }

    for (std::size_t mi = 0; mi < messages.size(); ++mi) {
        auto& message = messages[mi];
        if (message.m_images.empty()) continue;
        bool changed = false;
        for (std::size_t ii = 0; ii < message.m_images.size(); ++ii) {
            if (dropped[mi][ii]) {
                changed = true;
                break;
            }
        }
        if (!changed) continue;
        std::vector<CLFImageRef> kept;
        kept.reserve(message.m_images.size());
        for (std::size_t ii = 0; ii < message.m_images.size(); ++ii) {
            if (dropped[mi][ii]) {
                appendImageOmitted(message, message.m_images[ii]);
            } else {
                kept.push_back(std::move(message.m_images[ii]));
            }
        }
        message.m_images = std::move(kept);
    }
}

} // namespace CLF::CLFCore
