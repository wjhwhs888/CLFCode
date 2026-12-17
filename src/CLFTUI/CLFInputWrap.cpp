// CLFInputWrap.cpp — 输入框长单行软换行布局（纯计算，易测试）

#include "CLFTUI/CLFInputWrap.hpp"

#include "CLFTypes/CLFTextUtil.hpp"

#include <algorithm>
#include <cstddef>

namespace CLF::CLFTUI {
namespace {

std::size_t glyphNext(const std::string& s, std::size_t begin) {
    if (begin >= s.size()) return s.size();
    const unsigned char c = static_cast<unsigned char>(s[begin]);
    std::size_t len = 1;
    if ((c & 0xE0u) == 0xC0u) len = 2;
    else if ((c & 0xF0u) == 0xE0u) len = 3;
    else if ((c & 0xF8u) == 0xF0u) len = 4;
    if (begin + len > s.size()) len = 1;
    for (std::size_t k = 1; k < len; ++k) {
        if ((static_cast<unsigned char>(s[begin + k]) & 0xC0u) != 0x80u) {
            len = 1;
            break;
        }
    }
    return begin + len;
}

} // namespace

CLFInputDisplayLayout layoutInputDisplay(const std::string& text, int cursorPos, int wrapWidth) {
    using CLF::CLFCore::CLFTextUtil;
    CLFInputDisplayLayout layout;
    const int widthLimit = std::max(1, wrapWidth);
    std::size_t lineStart = 0;
    int lineId = 0;
    while (true) {
        const std::size_t nl = text.find('\n', lineStart);
        const std::size_t lineEnd = nl == std::string::npos ? text.size() : nl;
        if (lineStart == lineEnd) {
            layout.m_rows.push_back(CLFInputDisplayRow{"", static_cast<int>(lineStart),
                                                      static_cast<int>(lineStart), lineId});
        } else {
            std::string display;
            int displayWidth = 0;
            std::size_t rowStart = lineStart;
            for (std::size_t i = lineStart; i < lineEnd;) {
                const std::size_t next = std::min(glyphNext(text, i), lineEnd);
                std::string glyph = text.substr(i, next - i);
                if (glyph == "\r") glyph = " ";   // 与FTXUI原输入一致：\r不产生真实换行
                const int gw = std::max(0, CLFTextUtil::renderDisplayWidth(glyph));
                if (!display.empty() && displayWidth + gw > widthLimit) {
                    layout.m_rows.push_back(CLFInputDisplayRow{display, static_cast<int>(rowStart),
                                                              static_cast<int>(i), lineId});
                    display.clear();
                    displayWidth = 0;
                    rowStart = i;
                }
                display += glyph;
                displayWidth += gw;
                i = next;
            }
            layout.m_rows.push_back(CLFInputDisplayRow{display, static_cast<int>(rowStart),
                                                      static_cast<int>(lineEnd), lineId});
        }
        if (nl == std::string::npos) break;
        lineStart = nl + 1;
        ++lineId;
    }
    layout.m_logicalLines = lineId + 1;
    layout.m_softWrapped = layout.m_rows.size() > static_cast<std::size_t>(layout.m_logicalLines);

    const int textBytes = static_cast<int>(text.size());
    const int cursor = std::max(0, std::min(cursorPos, textBytes));
    layout.m_cursorRow = static_cast<int>(layout.m_rows.size()) - 1;
    layout.m_cursorBegin = layout.m_cursorEnd =
        static_cast<int>(layout.m_rows.back().m_text.size());
    for (std::size_t r = 0; r < layout.m_rows.size(); ++r) {
        const auto& row = layout.m_rows[r];
        if (cursor >= row.m_sourceBegin && cursor < row.m_sourceEnd) {
            const int offset = cursor - row.m_sourceBegin;
            std::size_t g = 0;
            while (g < row.m_text.size()) {
                const std::size_t n = glyphNext(row.m_text, g);
                if (offset < static_cast<int>(n)) {
                    layout.m_cursorRow = static_cast<int>(r);
                    layout.m_cursorBegin = static_cast<int>(g);
                    layout.m_cursorEnd = static_cast<int>(n);
                    return layout;
                }
                g = n;
            }
        }
        if (cursor == row.m_sourceEnd) {
            if (r + 1 < layout.m_rows.size() && layout.m_rows[r + 1].m_logicalLine == row.m_logicalLine) {
                // 软换行边界：光标显示在下一显示行行首，不落到上一行保留列之外。
                layout.m_cursorRow = static_cast<int>(r + 1);
                layout.m_cursorBegin = 0;
                layout.m_cursorEnd = 0;
                const auto& next = layout.m_rows[r + 1];
                if (!next.m_text.empty()) {
                    layout.m_cursorEnd = static_cast<int>(glyphNext(next.m_text, 0));
                }
                return layout;
            }
            // 真实行尾/换行符前/全文尾：光标在行尾空格cell；与FTXUI原语一致。
            layout.m_cursorRow = static_cast<int>(r);
            layout.m_cursorBegin = layout.m_cursorEnd = static_cast<int>(row.m_text.size());
            return layout;
        }
    }
    return layout;
}

} // namespace CLF::CLFTUI
