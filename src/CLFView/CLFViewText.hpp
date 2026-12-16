// CLFViewText.hpp — 视图文本安全净化与显示宽度（设计 v1.2 §八/§13.7）
//
// 定位：clf_view 纯工具（只依赖 clf_types 的 CLFTextUtil/CLFEncoding），无 FTXUI/IO。
// 不可信文本（工具 stdout/stderr、文件正文、网页、插件参数/输出等）进入视图前
// 必须经 sanitizeUntrusted：
//   - CRLF / 孤立 CR → LF
//   - TAB 从当前显示列补空格至下一 4 列停靠位
//   - 除 LF 外 C0、DEL、C1、ESC/CSI/OSC/BEL/BS 等控制字符每个显示为 `\xHH`
//     （两位大写十六进制；如 NUL→`\x00`、ESC→`\x1B`）
//   - U+202A–202E、U+2066–2069 双向控制符显示为 `\uXXXX`（四位大写）
//   - 非法 UTF-8 / 孤立代理 → U+FFFD（复用 CLFEncoding::sanitizeUtf8）
//   - 其余合法 UTF-8（含 CJK/emoji/零宽组合符）原样保留
// 结果绝不含可执行终端控制序列，可安全送入 FTXUI text()/plog/复制。
//
// 宽度约定：使用项目渲染口径 CLFTextUtil::renderDisplayWidth（FTXUI 布局同表，
// CJK/宽 emoji=2，其余=1；与现有 TUI 行宽一致）。调用方应传已净化纯文本；
// 不解析/保留 ANSI（控制序列已变为可见 `\x1B` 文本）。
//
// example:
//   auto safe = CLF::CLFView::CLFViewText::sanitizeUntrusted(raw);
//   auto one  = CLF::CLFView::CLFViewText::truncateToWidth(safe, 40);
//   auto lines = CLF::CLFView::CLFViewText::wrapToWidth(safe, 40);

#pragma once

#include <string>
#include <vector>

namespace CLF::CLFView {

class CLFViewText {
public:
    // 不可信原文 → 安全可见 UTF-8 文本（规则见文件头）。
    static std::string sanitizeUntrusted(const std::string& raw);

    // 渲染口径显示宽度（CLFTextUtil::renderDisplayWidth；仅用于已净化纯文本）。
    static int displayWidth(const std::string& sanitized);

    // 单行紧凑截断：总宽 ≤ maxWidth（含省略号 `…`）；不切坏 UTF-8 码点；
    // 原串已适配则原样返回。maxWidth<=0 返回空串。
    static std::string truncateToWidth(const std::string& sanitized, int maxWidth,
                                       const std::string& ellipsis = "…");

    // 详情硬换行：按显示宽度切为 ≤maxWidth 的段，不丢内容、不劈 UTF-8 码点；
    // maxWidth<=0 返回 {sanitized}（不折）；空串返回空向量。
    // 输入应为已净化的单行文本（换行由调用方先按 LF 拆分）。
    static std::vector<std::string> wrapToWidth(const std::string& sanitized, int maxWidth);
};

} // namespace CLF::CLFView
