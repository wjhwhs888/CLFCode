// CLFInputWrap.hpp — 输入框显示层软换行（不改输入文本，不修改第三方FTXUI）
#pragma once

#include <string>
#include <vector>

namespace CLF::CLFTUI {

// 一行输入显示行，对应原文[begin,end)字节区间（不含真实换行符）。
struct CLFInputDisplayRow {
    std::string m_text;       // 绘制副本；仅把\r显示为空格，其余与原文区间等字节
    int m_sourceBegin = 0;
    int m_sourceEnd = 0;
    int m_logicalLine = 0;   // 同一个真实行因软换行拆出的多行共享id
};

struct CLFInputDisplayLayout {
    std::vector<CLFInputDisplayRow> m_rows;
    int m_cursorRow = 0;
    int m_cursorBegin = 0;   // 光标glyph在所在显示行字节区间；尾部光标begin=end=size
    int m_cursorEnd = 0;
    int m_logicalLines = 1;
    bool m_softWrapped = false;
};

// 按终端显示宽度软换行（CJK宽字符aware），光标字节位置映射到显示行/glyph。
// wrapWidth为正的可用列数；只读原文，不插入任何实际换行。
CLFInputDisplayLayout layoutInputDisplay(const std::string& text, int cursorPos, int wrapWidth);

} // namespace CLF::CLFTUI
