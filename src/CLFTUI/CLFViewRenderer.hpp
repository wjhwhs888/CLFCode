// CLFViewRenderer.hpp — 类型化视图块 → 纯文本行（设计 v1.2 §3.1–§3.4/§13.7）
//
// 纯函数渲染层（不含 FTXUI 控件/无 I/O/无 ANSI 颜色码）：
//   - 输入 CLFViewStore 的块快照或块向量 + 选项
//   - 输出带语义 tone 的显示行（renderer 上层再决定 FTXUI 颜色）
//   - 紧凑：单行截断到宽度；详细：按宽度硬换行不丢内容
//   - ASCII 符号 fallback（✓→[OK] 等，只影响宿主生成的标题前缀）
//   - User 前缀 ❯ ；工具/错误/通知以 block.title 为首行，附加行缩进两格
//
// 当前为 V1-C 第一阶段纯文本布局；CLFRepl/FTXUI 接线、Ctrl+O、颜色主题、
// 活动条等由后续批次补齐，不在此宣称完整 golden/阶段验收。

#pragma once

#include <string>
#include <vector>

#include "CLFView/CLFViewTypes.hpp"

namespace CLF::CLFTUI {

class CLFViewStore;

// 思考行可见性（§13 B8）：legacy非rich保持旧行为；rich默认compact不绘制思考
// 噪声，用户显式Ctrl+T或在Ctrl+O详细/ui.verbose审计时显示并展开推理行。
// 仅决定是否绘制已有snapshot思考行，不改变模型推理/快照/落库内容。
inline bool shouldRenderThinkingRows(bool richView, bool showThinking,
                                     bool auditView) noexcept {
    return !richView || showThinking || auditView;
}
inline bool shouldExpandThinkingLines(bool showThinking, bool auditView) noexcept {
    return showThinking || auditView;
}

struct CLFViewRenderOptions {
    int  m_width = 80;           // 目标显示宽度（列）
    bool m_detailed = false;     // Ctrl+O 全局详细视图
    bool m_asciiSymbols = false; // 无色/ASCII 兜底标题前缀
    bool m_verbose = false;      // ui.verbose 调试：工具块实时内联完整安全 copyText
};

struct CLFViewRenderedLine {
    std::string m_text;
    CLF::CLFView::CLFViewTone m_tone = CLF::CLFView::CLFViewTone::Normal;
};

class CLFViewRenderer {
public:
    static std::vector<CLFViewRenderedLine> render(
        const std::vector<CLF::CLFView::CLFViewBlock>& blocks,
        const CLFViewRenderOptions& options = {});

    static std::vector<CLFViewRenderedLine> render(
        const CLFViewStore& store,
        const CLFViewRenderOptions& options = {});
};

} // namespace CLF::CLFTUI
