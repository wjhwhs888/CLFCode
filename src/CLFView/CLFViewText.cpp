// CLFViewText.cpp — 视图文本安全净化与显示宽度实现（设计 v1.2 §13.7）

#include "CLFView/CLFViewText.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "CLFTypes/CLFEncoding.hpp"
#include "CLFTypes/CLFTextUtil.hpp"

namespace CLF::CLFView {

namespace {

using CLF::CLFCore::CLFEncoding;
using CLF::CLFCore::CLFTextUtil;

// 已由 CLFEncoding::sanitizeUtf8 保证合法 UTF-8；此处解码单个码点。
// 返回值 = 码点与占用字节数。
struct Decoded {
    std::uint32_t m_cp = 0xFFFD;
    std::size_t m_len = 1;
};

Decoded decodeAt(const std::string& s, std::size_t pos) {
    const unsigned char c0 = static_cast<unsigned char>(s[pos]);
    if (c0 < 0x80) return Decoded{static_cast<std::uint32_t>(c0), 1};
    if ((c0 & 0xE0) == 0xC0 && pos + 1 < s.size()) {
        return Decoded{((static_cast<std::uint32_t>(c0) & 0x1Fu) << 6)
                         | (static_cast<unsigned char>(s[pos + 1]) & 0x3Fu), 2};
    }
    if ((c0 & 0xF0) == 0xE0 && pos + 2 < s.size()) {
        return Decoded{((static_cast<std::uint32_t>(c0) & 0x0Fu) << 12)
                         | ((static_cast<unsigned char>(s[pos + 1]) & 0x3Fu) << 6)
                         | (static_cast<unsigned char>(s[pos + 2]) & 0x3Fu), 3};
    }
    if ((c0 & 0xF8) == 0xF0 && pos + 3 < s.size()) {
        return Decoded{((static_cast<std::uint32_t>(c0) & 0x07u) << 18)
                         | ((static_cast<unsigned char>(s[pos + 1]) & 0x3Fu) << 12)
                         | ((static_cast<unsigned char>(s[pos + 2]) & 0x3Fu) << 6)
                         | (static_cast<unsigned char>(s[pos + 3]) & 0x3Fu), 4};
    }
    return Decoded{0xFFFD, 1};
}

void appendHexByte(std::string& out, unsigned int value) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "\\x%02X", value & 0xFFu);
    out += buf;
}

void appendHexCodepoint(std::string& out, std::uint32_t cp) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned int>(cp));
    out += buf;
}

bool isBidiControl(std::uint32_t cp) {
    return (cp >= 0x202Au && cp <= 0x202Eu)
        || (cp >= 0x2066u && cp <= 0x2069u);
}

} // namespace

std::string CLFViewText::sanitizeUntrusted(const std::string& raw) {
    // 先修正非法 UTF-8（每个非法字节 → U+FFFD），后续按合法码点处理。
    const std::string valid = CLFEncoding::sanitizeUtf8(raw);
    std::string out;
    out.reserve(valid.size());

    int column = 0;   // 当前显示列（自最近 LF 起）；用于 TAB 4 列停靠位
    for (std::size_t i = 0; i < valid.size();) {
        const Decoded d = decodeAt(valid, i);
        const std::uint32_t cp = d.m_cp;

        if (cp == '\r') {
            // CRLF 或孤立 CR → 单个 LF；重置列计数。
            i += d.m_len;
            if (i < valid.size() && valid[i] == '\n') ++i;
            out += '\n';
            column = 0;
            continue;
        }
        if (cp == '\n') {
            out += '\n';
            column = 0;
            i += d.m_len;
            continue;
        }
        if (cp == '\t') {
            int spaces = 4 - (column % 4);
            if (spaces <= 0) spaces = 4;
            out.append(static_cast<std::size_t>(spaces), ' ');
            column += spaces;
            i += d.m_len;
            continue;
        }
        if (cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu)) {
            // C0（除已处理的 LF/TAB）、DEL、C1 → 可见转义文本。
            appendHexByte(out, static_cast<unsigned int>(cp));
            column += 4;
            i += d.m_len;
            continue;
        }
        if (isBidiControl(cp)) {
            appendHexCodepoint(out, cp);
            column += 6;
            i += d.m_len;
            continue;
        }

        // 合法普通文本原样保留（CJK/emoji/零宽组合符等）。
        out.append(valid, i, d.m_len);
        if (cp < 0x80u) column += 1;
        else column += CLFTextUtil::renderDisplayWidth(valid.substr(i, d.m_len));
        i += d.m_len;
    }
    return out;
}

int CLFViewText::displayWidth(const std::string& sanitized) {
    return CLFTextUtil::renderDisplayWidth(sanitized);
}

std::string CLFViewText::truncateToWidth(const std::string& sanitized, int maxWidth,
                                         const std::string& ellipsis) {
    if (maxWidth <= 0) return std::string();
    const int full = displayWidth(sanitized);
    if (full <= maxWidth) return sanitized;

    const int ellW = displayWidth(ellipsis);
    if (ellW > maxWidth) {
        return CLFTextUtil::renderSubstrByWidth(sanitized, maxWidth);
    }
    const int budget = maxWidth - ellW;
    if (budget <= 0) return ellipsis;
    return CLFTextUtil::renderSubstrByWidth(sanitized, budget) + ellipsis;
}

std::vector<std::string> CLFViewText::wrapToWidth(const std::string& sanitized, int maxWidth) {
    std::vector<std::string> parts;
    if (sanitized.empty()) return parts;
    if (maxWidth <= 0) {
        parts.push_back(sanitized);
        return parts;
    }

    std::size_t pos = 0;
    while (pos < sanitized.size()) {
        const std::size_t start = pos;
        int width = 0;
        while (pos < sanitized.size()) {
            const int cw = CLFTextUtil::renderCharWidth(sanitized, pos);
            if (width + cw > maxWidth) {
                if (pos == start) {
                    // 单字符比 maxWidth 还宽（如 maxWidth=1 的宽 CJK）：整码点单独
                    // 成段，不丢内容、不切坏 UTF-8；不进入死循环。
                    pos += CLFTextUtil::utf8CharLen(sanitized, pos);
                }
                break;
            }
            width += cw;
            pos += CLFTextUtil::utf8CharLen(sanitized, pos);
        }
        parts.push_back(sanitized.substr(start, pos - start));
    }
    return parts;
}

} // namespace CLF::CLFView
