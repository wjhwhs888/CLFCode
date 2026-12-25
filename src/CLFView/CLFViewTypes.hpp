// CLFViewTypes.hpp — CLFViewContract v1（设计-UI界面信息显示优化 v1.2 §2.2/§13）
//
// 进程内纯数据合同：不依赖 FTXUI / ANSI / core / TUI，不持有 Manager 指针、
// 回调或 HWND。后端领域事实经 CLFUiProjector 归一为这里的类型化块/事件，
// TUI 只渲染与交互。字段只追加；删除/改义需升 kClfViewProtocolVersion。
//
// 约定：
//   - 所有 m_text 为 UTF-8 纯文本（无 ANSI 装饰）；不可信原文放数据行并由
//     renderer 净化/转义，宿主才生成标题与边界。
//   - m_trusted=false 的文本必须按数据净化（m_sanitizeAsData=true）。
//   - 颜色/缩进/列宽/折叠表现由 TUI renderer 决定；这里只有语义 tone。
//   - 附件只复制 CLFImageRef 的四个持久字段，绝不带 CUA captureTag/sidecar。

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace CLF::CLFView {

inline constexpr int kClfViewProtocolVersion = 1;

// 块种类（设计 §2.2；BackgroundJobNotice 为 §5.3 的同类通知身份）。
enum class CLFViewBlockKind : std::uint8_t {
    User = 0,
    Assistant,
    ToolInvocation,
    CommandOutput,
    FileExcerpt,
    DiffCard,
    SearchResult,
    ImagePlaceholder,
    SystemNotice,
    SubagentNotice,
    BackgroundJobNotice,
    Error,
    Diagnostic,
    Usage
};

// 块生命周期/终态（§2.2/§13.3）。终态之后的 Updated/相反终态必须被忽略。
enum class CLFViewBlockStatus : std::uint8_t {
    Streaming = 0,
    Running,
    Ok,
    Failed,
    Cancelled,
    Uncertain,
    Interrupted,
    Notice,
    DispatchedUnverified,   // 工具 outcome：↗ 已派发·未验证（终态，不显示 ✓）
    Partial                 // 工具 outcome：◐ 部分完成（终态，不显示 ✓）
};

// 语义 tone：renderer 映射到颜色/无色文本标记；不得仅靠颜色表达状态。
enum class CLFViewTone : std::uint8_t {
    Normal = 0,
    Muted,
    Success,
    Warning,
    Error,
    Added,
    Removed,
    Context
};

// 视图事件种类（§2.2/§13.3/§13.4）。
//   BlockOpened/Updated/Closed：按 (m_turnId, m_blockId) 更新同一块
//   AssistantDelta：仅流式预览，替换而非追加
//   TransientStatus/FinalError：重试瞬态入状态槽；终态失败才落块
enum class CLFViewEventKind : std::uint8_t {
    BlockOpened = 0,
    BlockUpdated,
    BlockClosed,
    AssistantDelta,
    TransientStatus,
    FinalError
};

// 只保留 CLFImageRef 的持久字段（无 captureTag）。
struct CLFViewAttachment {
    std::string m_path;
    std::string m_mimeType;
    std::uintmax_t m_sizeBytes = 0;
    std::string m_source;
};

struct CLFViewLine {
    std::string m_text;
    CLFViewTone m_tone = CLFViewTone::Normal;
};

// 一个逻辑对话块；工具调用卡以 m_blockId="tool:"+callId，
// 流式 Assistant 以 m_blockId="assistant:"+turnId；身份键为 (m_turnId,m_blockId)。
struct CLFViewBlock {
    std::string m_blockId;
    std::string m_turnId;
    // §13.6 类型化通知稳定身份：taskId + ":" + 终态枚举码（不含可变文案）。
    // 非空时 Store 以它作为幂等键；普通块保持空。
    std::string m_noticeId;
    std::string m_callId;
    std::string m_taskId;
    CLFViewBlockKind m_kind = CLFViewBlockKind::Assistant;
    CLFViewBlockStatus m_status = CLFViewBlockStatus::Streaming;
    std::string m_title;
    std::string m_subtitle;
    // 工具卡主命令/动作行（中性Muted，始终在状态行上方）；空=旧块按m_title单行原样。
    // 例：`⚙ execute_command git status…`；终态绿色/红色结果仍用m_title。
    std::string m_actionText;
    // 默认浅色摘要预览因预算隐藏的行数；>0时compact显示`… +N 行 · Ctrl+O 展开`。
    int m_summaryHiddenLines = 0;
    std::vector<CLFViewLine> m_lines;
    // 可选 tone-aware 详情行（如写操作 diff 预览：Added/Removed 着色）；非空时
    // detailed/verbose 优先按这些行渲染，copyText 仍是纯文本回退/复制/预算对象。
    std::vector<CLFViewLine> m_detailLines;
    bool m_collapsible = false;
    bool m_defaultExpanded = true;
    // 默认紧凑主显示区隐藏低信号成功簿记（todo_write/compress_context成功）；
    // Ctrl+O详细视图/ui.verbose仍可审计；失败/取消/不确定永不隐藏。普通对话默认false。
    bool m_compactHidden = false;
    // 高信号小diff：成功写操作且后端完整计数与着色预览对齐、总改动≤24时，
    // 默认compact主显示直接显示m_detailLines改动/上下文；大/截断/不完整预览
    // 保持仅标题摘要，Ctrl+O/verbose照旧可审计。
    bool m_compactDetailVisible = false;
    // 大 diff 紧凑折叠（设计 v1.2 §13.2）：只有后端未裁剪完整预览、计数对齐且
    // C>24 时由 Projector 认证。Renderer compact 显示前12 + 折叠提示 + 末6
    // 个 Added/Removed 行（保留原行号文本/tone）；不完整/截断时仅标题摘要。
    bool m_compactDiffFolded = false;
    int m_previewLines = 0;
    std::string m_copyText;       // 已净化纯文本；不含宿主装饰
    // Ctrl+O/verbose按需安全输入（如execute_command完整命令，后端限长/净化）；
    // 默认compact不绘制，CUA永不填充。空=无。
    std::string m_inputText;
    bool m_trusted = false;       // 宿主生成的标题/状态为 true；工具原文为 false
    bool m_sanitizeAsData = true; // 不可信原文必须净化显示
    std::vector<CLFViewAttachment> m_attachments;

    // 详情保留预算（§13.2/§13.7）：detail(copyText for ToolInvocation) 超限时
    // 只保留实际留存文本，copyText 不含装饰/截断标记；标记由 renderer 追加。
    bool m_detailTruncated = false;
    std::string m_detailTruncateReason;   // 如 "单块上限"/"显示上限"；空=未截断
};

// 单条视图事件；m_revision 单调递增（来自 projector/store）。
// Block* 事件以 m_block 为载荷；AssistantDelta/TransientStatus 用 m_text/m_tone。
struct CLFViewEvent {
    int m_protocolVersion = kClfViewProtocolVersion;
    std::uint64_t m_revision = 0;
    CLFViewEventKind m_kind = CLFViewEventKind::BlockOpened;
    CLFViewBlock m_block;
    std::string m_text;
    CLFViewTone m_tone = CLFViewTone::Normal;
};

// 设计 §3.3/§13.2/§13.5 的固定阈值/上限（CLFUiLimits v1）。
struct CLFUiLimits {
    static constexpr int kCompactCommandInlineLines = 2;   // v1旧阈值保留兼容；新呈现用下行预算
    static constexpr int kCompactCommandPreviewLines = 4;  // 用户2026-12-17修订：浅色摘要默认最多4行，8行过长
    static constexpr int kFailurePreviewLines = 3;
    static constexpr int kDiffFullMaxChanged = 24;   // C≤24 全显
    static constexpr int kDiffHeadChanged = 12;      // C>24 前 12
    static constexpr int kDiffTailChanged = 6;       // 后 6；折叠提示 F=C−18
    static constexpr int kDiffCompactMaxChanged = 60; // 每工具卡已渲染改动行预算
    static constexpr std::size_t kDetailMaxBytesPerBlock = 256u * 1024u;
    static constexpr std::size_t kDetailMaxBytesPerStore = 8u * 1024u * 1024u;
    static constexpr int kActivityPanelMaxRows = 8;
    static constexpr int kActivitySnapshotMaxItems = 50;
    static constexpr int kShortLabelMaxChars = 40;
};

} // namespace CLF::CLFView
