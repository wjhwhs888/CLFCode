// qa_CLFInputWrap.cpp — 输入框显示层软换行布局（不改原文/真实换行）
#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFTUI/CLFInputWrap.hpp"
#include "CLFTypes/CLFTextUtil.hpp"

using namespace boost::ut;
using CLF::CLFTUI::CLFInputDisplayLayout;
using CLF::CLFTUI::layoutInputDisplay;

namespace {
std::string rowsJoined(const CLFInputDisplayLayout& layout) {
    std::string out;
    for (std::size_t i = 0; i < layout.m_rows.size(); ++i) {
        if (i && layout.m_rows[i].m_logicalLine != layout.m_rows[i - 1].m_logicalLine) out += '\n';
        out += layout.m_rows[i].m_text;
    }
    return out;
}
}

suite<"CLFInputWrap"> inputWrapSuite = [] {
    "短输入/文本尾/行内光标不启用软换行，光标保持原字节偏移"_test = [] {
        const std::string s = "hello";
        auto a = layoutInputDisplay(s, 3, 20);
        expect(a.m_rows.size() == 1_ul && !a.m_softWrapped && a.m_logicalLines == 1);
        expect(a.m_rows[0].m_text == s && a.m_rows[0].m_sourceBegin == 0 && a.m_rows[0].m_sourceEnd == 5);
        expect(a.m_cursorRow == 0 && a.m_cursorBegin == 3 && a.m_cursorEnd == 4);
        auto tail = layoutInputDisplay(s, 5, 20);
        expect(tail.m_cursorRow == 0 && tail.m_cursorBegin == 5 && tail.m_cursorEnd == 5);
        expect(s == "hello");   // 纯布局只读原文
    };

    "长ASCII单行按显示宽度软折：不插真实换行，行边界光标移到下一显示行行首，文末仍尾部空格光标"_test = [] {
        const std::string s = "abcdefghijklmnopqrstuvwxyz";
        auto a = layoutInputDisplay(s, 26, 10);
        expect(a.m_softWrapped && a.m_rows.size() == 3_ul);
        expect(a.m_rows[0].m_text == "abcdefghij" && a.m_rows[1].m_text == "klmnopqrst" && a.m_rows[2].m_text == "uvwxyz");
        expect(a.m_rows[0].m_sourceBegin == 0 && a.m_rows[0].m_sourceEnd == 10);
        expect(a.m_rows[1].m_sourceBegin == 10 && a.m_rows[1].m_sourceEnd == 20);
        expect(a.m_rows[2].m_sourceBegin == 20 && a.m_rows[2].m_sourceEnd == 26);
        expect(rowsJoined(a) == s);   // 同逻辑行，仅显示分行，没有插入\n
        expect(a.m_cursorRow == 2 && a.m_cursorBegin == 6 && a.m_cursorEnd == 6);
        auto boundary = layoutInputDisplay(s, 10, 10);
        expect(boundary.m_cursorRow == 1 && boundary.m_cursorBegin == 0 && boundary.m_cursorEnd == 1);
        auto inside = layoutInputDisplay(s, 19, 10);
        expect(inside.m_cursorRow == 1 && inside.m_cursorBegin == 9 && inside.m_cursorEnd == 10);
        auto first = layoutInputDisplay(s, 0, 10);
        expect(first.m_cursorRow == 0 && first.m_cursorBegin == 0 && first.m_cursorEnd == 1);
    };

    "CJK宽字符按显示宽度折行且不劈UTF-8：A修B/复C；边界/行内字节光标映射到完整glyph"_test = [] {
        const std::string s = "A修B复C";
        auto a = layoutInputDisplay(s, 5, 4);
        expect(a.m_softWrapped && a.m_rows.size() == 2_ul);
        expect(a.m_rows[0].m_text == "A修B" && a.m_rows[1].m_text == "复C");
        expect(CLF::CLFCore::CLFTextUtil::renderDisplayWidth(a.m_rows[0].m_text) == 4);
        expect(CLF::CLFCore::CLFTextUtil::renderDisplayWidth(a.m_rows[1].m_text) == 3);
        expect(rowsJoined(a) == s);
        // 复从原文字节5开始（3字节）；软边界后光标在第2显示行首字符完整glyph。
        expect(a.m_cursorRow == 1 && a.m_cursorBegin == 0 && a.m_cursorEnd == 3);
        expect(a.m_rows[1].m_text.substr(a.m_cursorBegin, a.m_cursorEnd - a.m_cursorBegin) == "复");
        auto before = layoutInputDisplay(s, 4, 4);   // B字符（第1行末尾）
        expect(before.m_cursorRow == 0 && before.m_cursorBegin == 4 && before.m_cursorEnd == 5);
        auto insideWide = layoutInputDisplay(s, 6, 4);   // 即使异常落在宽字符中间也不劈显示glyph
        expect(insideWide.m_cursorRow == 1 && insideWide.m_cursorBegin == 0 && insideWide.m_cursorEnd == 3);
    };

    "真实换行/空行/尾随换行保持原逻辑行；'\r'只显示为空格不产生换行；光标可在换行前后"_test = [] {
        const std::string s = "one\ntwo\n\nfour";
        auto a = layoutInputDisplay(s, 12, 20);   // four 尾
        expect(!a.m_softWrapped && a.m_logicalLines == 4 && a.m_rows.size() == 4_ul);
        expect(a.m_rows[0].m_text == "one" && a.m_rows[1].m_text == "two"
               && a.m_rows[2].m_text.empty() && a.m_rows[3].m_text == "four");
        expect(a.m_rows[0].m_logicalLine == 0 && a.m_rows[3].m_logicalLine == 3);
        expect(rowsJoined(a) == s);
        auto atNl = layoutInputDisplay(s, 3, 20);   // 换行符前=第一行尾
        expect(atNl.m_cursorRow == 0 && atNl.m_cursorBegin == 3 && atNl.m_cursorEnd == 3);
        auto afterNl = layoutInputDisplay(s, 4, 20);   // 换行后=第二行首t
        expect(afterNl.m_cursorRow == 1 && afterNl.m_cursorBegin == 0 && afterNl.m_cursorEnd == 1);
        auto trailing = layoutInputDisplay("one\n", 4, 20);
        expect(trailing.m_rows.size() == 2_ul && trailing.m_rows[1].m_text.empty());
        expect(trailing.m_cursorRow == 1 && trailing.m_cursorBegin == 0 && trailing.m_cursorEnd == 0);
        auto cr = layoutInputDisplay("a\rb", 3, 20);
        expect(cr.m_rows.size() == 1_ul && cr.m_rows[0].m_text == "a b");
        expect(cr.m_cursorRow == 0 && cr.m_cursorBegin == 3 && cr.m_cursorEnd == 3);
    };

    "越界光标钳制、空输入单显示行；软行拼接逐字等于原文，所有行宽不超预算（宽glyph可独占）"_test = [] {
        auto empty = layoutInputDisplay("", 9, 10);
        expect(empty.m_rows.size() == 1_ul && empty.m_rows[0].m_text.empty() && !empty.m_softWrapped);
        expect(empty.m_cursorRow == 0 && empty.m_cursorBegin == 0 && empty.m_cursorEnd == 0);
        auto neg = layoutInputDisplay("abc", -5, 10);
        expect(neg.m_cursorRow == 0 && neg.m_cursorBegin == 0 && neg.m_cursorEnd == 1);
        auto over = layoutInputDisplay("abc", 999, 10);
        expect(over.m_cursorRow == 0 && over.m_cursorBegin == 3 && over.m_cursorEnd == 3);
        const std::string longZh = "默认显示改成四行但输入框的长内容必须完整软换行不能只剩省略号结尾";
        auto a = layoutInputDisplay(longZh, static_cast<int>(longZh.size()), 12);
        expect(a.m_softWrapped && a.m_rows.size() > 2_ul);
        expect(rowsJoined(a) == longZh);
        for (const auto& row : a.m_rows) {
            const int w = CLF::CLFCore::CLFTextUtil::renderDisplayWidth(row.m_text);
            expect(w <= 12 || row.m_text.size() <= 2u);   // 仅单个宽glyph超过极小预算时允许独占
        }
        expect(a.m_cursorRow == static_cast<int>(a.m_rows.size()) - 1);
        expect(a.m_cursorBegin == static_cast<int>(a.m_rows.back().m_text.size()));
    };
};

int main() {}
