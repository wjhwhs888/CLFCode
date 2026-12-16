// qa_CLFViewText.cpp — UI V1-B 视图文本安全净化/宽度（设计 v1.2 §13.7，UI-DET-09 纯函数层）
// 精确字节 oracle：CRLF→LF、TAB 4 列停靠、C0/DEL/C1→\xHH、双向符→\uXXXX、
// 非法 UTF-8→U+FFFD、合法 Unicode/零宽组合符保留、宽度截断/硬换行不劈 UTF-8。

#include <boost/ut.hpp>

#include <cstdio>
#include <string>
#include <vector>

#include "CLFView/CLFViewText.hpp"

using namespace boost::ut;
using CLF::CLFView::CLFViewText;

namespace {

std::string hexByte(unsigned int value) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "\\x%02X", value & 0xFFu);
    return std::string(buf);
}

std::string join(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& p : parts) out += p;
    return out;
}

bool hasRawControl(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 && c != '\n') return true;
        if (c == 0x7F) return true;
    }
    return false;
}

} // anonymous namespace

const boost::ut::suite<"CLFViewText"> tests = [] {
    "DET-09：CRLF 与孤立 CR 归一到 LF；LF 保留"_test = [] {
        expect(CLFViewText::sanitizeUntrusted("a\r\nb\rc") == std::string("a\nb\nc"));
        expect(CLFViewText::sanitizeUntrusted("a\nb") == std::string("a\nb"));
        expect(CLFViewText::sanitizeUntrusted("\r\r\n") == std::string("\n\n"));
        expect(CLFViewText::sanitizeUntrusted("x\r") == std::string("x\n"));
    };

    "DET-09：除 LF/TAB 外全部 C0 与 DEL 每字节 → 两位大写 \\xHH，无原始控制字节"_test = [] {
        for (unsigned int v = 0; v <= 0x1Fu; ++v) {
            if (v == 0x09u || v == 0x0Au || v == 0x0Du) continue;
            std::string raw(1, static_cast<char>(v));
            const std::string got = CLFViewText::sanitizeUntrusted(raw);
            expect(got == hexByte(v)) << "byte=" << v << " got=" << got;
            expect(!hasRawControl(got));
        }
        const std::string del(1, static_cast<char>(0x7F));
        expect(CLFViewText::sanitizeUntrusted(del) == std::string("\\x7F"));
    };

    "DET-09：ESC/CSI/OSC/BEL/BS 注入被转义为可见文本，不可执行"_test = [] {
        const std::string ansi = "\x1B[31mred\x1B[0m";
        const std::string gotAnsi = CLFViewText::sanitizeUntrusted(ansi);
        expect(gotAnsi == std::string("\\x1B[31mred\\x1B[0m"));
        expect(!hasRawControl(gotAnsi));
        expect(gotAnsi.find('\x1B') == std::string::npos);

        const std::string osc = "\x1B]0;window-title\x07";
        const std::string gotOsc = CLFViewText::sanitizeUntrusted(osc);
        expect(gotOsc == std::string("\\x1B]0;window-title\\x07"));
        expect(!hasRawControl(gotOsc));

        expect(CLFViewText::sanitizeUntrusted(std::string(1, '\x08')) == std::string("\\x08"));
        expect(CLFViewText::sanitizeUntrusted(std::string(1, '\x07')) == std::string("\\x07"));
    };

    "DET-09：UTF-8 C1 控制（U+0080–U+009F）→ \\xHH 大写两位"_test = [] {
        const std::string nel("\xC2\x85", 2);          // U+0085
        expect(CLFViewText::sanitizeUntrusted(nel) == std::string("\\x85"));
        const std::string csi("\xC2\x9B", 2);          // U+009B
        expect(CLFViewText::sanitizeUntrusted(csi) == std::string("\\x9B"));
        const std::string low("\xC2\x80", 2);          // U+0080
        expect(CLFViewText::sanitizeUntrusted(low) == std::string("\\x80"));
        const std::string high("\xC2\x9F", 2);         // U+009F
        expect(CLFViewText::sanitizeUntrusted(high) == std::string("\\x9F"));
    };

    "DET-09：U+202A–202E 与 U+2066–2069 双向控制符 → \\uXXXX 大写"_test = [] {
        const std::string lre("\xE2\x80\xAA", 3);      // U+202A
        const std::string rlo("\xE2\x80\xAE", 3);      // U+202E
        const std::string lri("\xE2\x81\xA6", 3);      // U+2066
        const std::string pdi("\xE2\x81\xA9", 3);      // U+2069
        expect(CLFViewText::sanitizeUntrusted(lre) == std::string("\\u202A"));
        expect(CLFViewText::sanitizeUntrusted(rlo) == std::string("\\u202E"));
        expect(CLFViewText::sanitizeUntrusted(lri) == std::string("\\u2066"));
        expect(CLFViewText::sanitizeUntrusted(pdi) == std::string("\\u2069"));
        // 相邻普通文本保留；UI 显示的是反斜杠+u 的可见 ASCII，不是原双向符。
        const std::string mixed = std::string("a") + rlo + "b";
        const std::string got = CLFViewText::sanitizeUntrusted(mixed);
        expect(got == std::string("a\\u202Eb"));
        expect(got.find("\xE2\x80\xAE") == std::string::npos);
    };

    "DET-09：TAB 从当前显示列补空格至下一 4 列停靠位（含 CJK/转义文本/换行重置）"_test = [] {
        expect(CLFViewText::sanitizeUntrusted("\tb") == std::string("    b"));
        expect(CLFViewText::sanitizeUntrusted("a\tb") == std::string("a   b"));
        expect(CLFViewText::sanitizeUntrusted("ab\tb") == std::string("ab  b"));
        expect(CLFViewText::sanitizeUntrusted("abc\tb") == std::string("abc b"));
        expect(CLFViewText::sanitizeUntrusted("abcd\tb") == std::string("abcd    b"));
        // CJK 显示宽 2：中=2 → 补 2 空格到列 4
        expect(CLFViewText::sanitizeUntrusted("中\tb") == std::string("中  b"));
        // 换行重置列计数
        expect(CLFViewText::sanitizeUntrusted("abc\n\tb") == std::string("abc\n    b"));
        // 已转义的 ESC 文本可见宽度为 4（\x1B），TAB 从列 4 → 列 8 补 4 空格
        const std::string escTab = std::string("\x01\tb");
        expect(CLFViewText::sanitizeUntrusted(escTab) == std::string("\\x01    b"));
    };

    "DET-09：非法 UTF-8 / 孤立续字节 / 过长编码 / 孤立代理 → U+FFFD；不输出非法字节"_test = [] {
        const std::string repl = "\xEF\xBF\xBD";
        expect(CLFViewText::sanitizeUntrusted(std::string("\xFF", 1)) == repl);
        expect(CLFViewText::sanitizeUntrusted(std::string("\x80", 1)) == repl);
        expect(CLFViewText::sanitizeUntrusted(std::string("\xC0\xAF", 2)) == repl + repl);
        expect(CLFViewText::sanitizeUntrusted("a" + std::string("\xFF", 1) + "b") == "a" + repl + "b");
        // 孤立代理 ED A0 80：按项目 CLFEncoding::sanitizeUtf8 逐非法字节替换
        expect(CLFViewText::sanitizeUntrusted(std::string("\xED\xA0\x80", 3)) == repl + repl + repl);
    };

    "DET-09：合法 CJK/emoji/零宽组合符原样保留；净化幂等且无控制字节"_test = [] {
        const std::string cjk = "\xE4\xB8\xAD\xE6\x96\x87";          // 中文
        const std::string emoji = "\xF0\x9F\x98\x80";                // 😀
        const std::string combining = "e\xCC\x81";                   // e + U+0301
        const std::string zwj = "\xE2\x80\x8D";                      // U+200D
        expect(CLFViewText::sanitizeUntrusted(cjk) == cjk);
        expect(CLFViewText::sanitizeUntrusted(emoji) == emoji);
        expect(CLFViewText::sanitizeUntrusted(combining) == combining);
        expect(CLFViewText::sanitizeUntrusted(zwj) == zwj);
        expect(CLFViewText::sanitizeUntrusted(cjk + emoji + combining + zwj)
               == cjk + emoji + combining + zwj);

        std::string raw = "a\r\n" + std::string("\x1B[31m") + "红" + std::string("\xC2\x85")
                        + "e\xCC\x81" + std::string("\xE2\x80\xAE") + std::string("\xFF", 1) + "\tend";
        const std::string once = CLFViewText::sanitizeUntrusted(raw);
        expect(!hasRawControl(once));
        expect(CLFViewText::sanitizeUntrusted(once) == once);   // 转义文本再次净化不漂移
    };

    "DET-08/09：显示宽度与单行截断（含省略号计宽、UTF-8 码点安全）"_test = [] {
        expect(CLFViewText::displayWidth("abc") == 3);
        expect(CLFViewText::displayWidth("中文abc") == 7);
        expect(CLFViewText::displayWidth("\xF0\x9F\x98\x80\xF0\x9F\x98\x80") == 4);
        expect(CLFViewText::displayWidth("") == 0);

        expect(CLFViewText::truncateToWidth("abcdef", 4) == std::string("abc…"));
        expect(CLFViewText::displayWidth(CLFViewText::truncateToWidth("abcdef", 4)) == 4);
        expect(CLFViewText::truncateToWidth("abcdef", 6) == std::string("abcdef"));
        expect(CLFViewText::truncateToWidth("中文abc", 6) == std::string("中文a…"));
        expect(CLFViewText::displayWidth(CLFViewText::truncateToWidth("中文abc", 6)) == 6);
        expect(CLFViewText::truncateToWidth("中文abc", 7) == std::string("中文abc"));
        expect(CLFViewText::truncateToWidth("中文abc", 1) == std::string("…"));
        expect(CLFViewText::truncateToWidth("中文abc", 0) == std::string(""));
        expect(CLFViewText::truncateToWidth("abcdef", 4, "...") == std::string("a..."));
        expect(CLFViewText::displayWidth(CLFViewText::truncateToWidth("abcdef", 4, "...")) == 4);
        // 宽 emoji 不半切：2+2 宽，max3 → 一个 emoji + 省略号
        expect(CLFViewText::truncateToWidth("\xF0\x9F\x98\x80\xF0\x9F\x98\x80", 3)
               == std::string("\xF0\x9F\x98\x80…"));
        expect(CLFViewText::displayWidth(CLFViewText::truncateToWidth(
            "\xF0\x9F\x98\x80\xF0\x9F\x98\x80", 3)) == 3);
    };

    "DET-08/09：详情硬换行按显示宽度切段、不丢内容、不劈 UTF-8 码点"_test = [] {
        auto p = CLFViewText::wrapToWidth("abcdef", 4);
        expect(p.size() == 2_ul);
        expect(p.size() == 2_ul && p[0] == std::string("abcd") && p[1] == std::string("ef"));
        expect(join(p) == std::string("abcdef"));

        p = CLFViewText::wrapToWidth("中文abc", 4);
        expect(p.size() == 2_ul);
        expect(p.size() == 2_ul && p[0] == std::string("中文") && p[1] == std::string("abc"));
        for (const auto& part : p) expect(CLFViewText::displayWidth(part) <= 4);

        p = CLFViewText::wrapToWidth("a中文", 3);
        expect(p.size() == 2_ul);
        expect(p.size() == 2_ul && p[0] == std::string("a中") && p[1] == std::string("文"));

        const std::string emojis = "\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80";
        p = CLFViewText::wrapToWidth(emojis, 2);
        expect(p.size() == 3_ul);
        expect(join(p) == emojis);
        for (const auto& part : p) expect(CLFViewText::displayWidth(part) == 2);

        p = CLFViewText::wrapToWidth("abcdef", 0);
        expect(p.size() == 1_ul && p[0] == std::string("abcdef"));
        expect(CLFViewText::wrapToWidth("", 4).empty());
    };
};

int main() {}
