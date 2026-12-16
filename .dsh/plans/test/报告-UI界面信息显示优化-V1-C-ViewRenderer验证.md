# UI 界面信息显示优化 — V1-C 纯文本 ViewRenderer 验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `484f3eb`（V0/V1-A/V1-B 已入库）
- **依据**：设计 v1.2 §3.1–§3.4/§13.7（角色/工具卡基础布局、tone、宽度、ASCII fallback、紧凑/详细差异）；测试 v1.0 DET/REN 纯布局部分
- **状态**：**纯文本 `CLFViewRenderer` 第一阶段已实现并通过新增自动化；尚未接 Repl/FTXUI，界面输出无变化，非 V1 阶段/正式 golden 验收。**

## 一、实现

新增 `src/CLFTUI/CLFViewRenderer.hpp/.cpp`（`clf_tui`，纯函数无 FTXUI 控件/无 I/O/不生成 ANSI）：
- `CLFViewRenderOptions { m_width=80; m_detailed=false; m_asciiSymbols=false; }`
- `CLFViewRenderedLine { m_text; m_tone; }`（语义 tone 由上层再映射颜色；无色/纯文本路径直接可用）
- `CLFViewRenderer::render(blocks, options)` 与 `render(store, options)`：
  - **User**：每行前缀 `❯ `（ASCII 模式 `> `）；正文来自 block.lines（无 lines 时回退 copyText）。正文行 tone 保持（Normal 默认）。
  - **Assistant**：正文行原样（无前缀）；tone 保持；流式预览/最终全文已由 Store 保证不重复。
  - **其他块（工具/错误/通知等）**：先输出 `block.title`（已由 Projector 生成的宿主标题/图标/摘要），tone 由 `m_status` 映射：Ok→Success；Failed→Error；Cancelled/Interrupted/Uncertain/DispatchedUnverified/Partial→Warning；Notice→Muted；Streaming/Running→Normal。附加数据行缩进两格 `  ` 并保留 line.m_tone。无 title 的块只输出附加行。
  - **紧凑**：每行按可用宽度（总宽−前缀显示宽）用 `CLFViewText::truncateToWidth` 单行截断（含 …，不劈 UTF-8）。
  - **详细**（`m_detailed=true`）：用 `CLFViewText::wrapToWidth` 按宽度硬换行不丢内容；续行前缀用与首行前缀等宽的 spaces 对齐。非 Assistant/User 块额外显示已净化 `m_copyText`（Muted tone，仍硬换行）。
  - **ASCII fallback**（`m_asciiSymbols=true`）：标题开头 `✓→[OK]`、`✗→[FAIL]`、`⏹→[STOP]`、`↗→[sent-unverified]`、`◐→[partial]`；`?` 不变；User 前缀 `> `。
  - 空 store/空 blocks → 空输出。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0；`CLFViewRenderer.cpp`、`qa_CLFViewRenderer` 生成 |
| 新渲染器纯布局测试 | `.\bin\Debug\qa_CLFViewRenderer.exe` | **PASS — 5 tests / 82 asserts**，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **78/78 passed，11.74s**，exit 0（原 77 + 新 1；上一批偶发 AB-10 本次未复现） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFViewRenderer` 覆盖：
- 空 store/空 blocks → 无行。
- Projector→Store→Renderer 端到端（纯内存）：User `❯ 你好`；Assistant final 两行正文原样；read_file typed 摘要行精确 `✓ read_file a.txt:1-2 · 2 行 · 10 B` 且 Success tone；工具失败标题 Error + `  boom` / `  second` 两行缩进 Error tone。
- 状态 tone 映射 + ASCII fallback 逐项（Ok/Failed/Cancelled/Uncertain/DispatchedUnverified/Partial/Running）；Unicode 模式保留 glyph；User ASCII 前缀 `> ` 与 Unicode `❯ `。
- 宽度 20/40/80 的紧凑行全部 `displayWidth≤宽`，长内容出现省略号（宽20/40）；CJK/emoji/中文混排不劈 UTF-8 由 `CLFViewText` 单测+此处宽度断言覆盖。
- 详细模式宽20：长助手回答硬换行后拼回==原文（仅一份，不重复流式预览）；每行≤20；User 详细续行前缀与 `❯ ` 等宽对齐；工具 compact 不显示 copyText，detailed 以 `  raw copy line` Muted 行显示；tool summary 行缩进两格。

## 三、未做 / 偏差（不宣称）

- **未接 `CLFRepl`/`CLFTerminal`/FTXUI，界面输出完全未变**；`CLFViewRenderer` 尚未被生产代码调用（仅 qa）。
- 不是完整 rich golden：无 FTXUI Element/Screen 布局、无颜色主题/NO_COLOR 实际渲染、无逐角色视觉样式（颜色/加粗/框）、无块间空行/回合分隔美化、无 spinner/状态栏/todo/活动条/瞬态槽渲染；ASCII fallback 只处理标题前缀 glyph 与本渲染器产生的 User 前缀，不处理正文内用户自己输入的 emoji/全角符号。
- **无 `Ctrl+O` 全局详细投影切换/滚动锚定、无 `ui.verbose` 实时内联、无详情复制/copyText 边界、无 256KiB/8MiB 上限**；当前 detailed 只是同函数的一个选项，未接按键/配置。
- 无 `CLFViewStore` 的 detail 保留预算/淘汰；无 DiffCard 24-12-6-60 渲染；无 Activity/PRG；无通知类型化渲染。
- 其他工具 stats（search/list/web）与 write diff/typed warnings/safeInput 尚未填；`factsComplete` 仍 false。
- 正式测试 90 项未整体回填 PASS；UI-REN-01 golden、UI-DET 等仍 NOT RUN；无真实 TTY/CUA 人工 M 项。

## 四、下一步

1. **V1-C 接线**：把 Projector+Store+Renderer 接进 `CLFRepl`/FTXUI（ui.render_mode rich/plain 生效、颜色/tone→FTXUI、流式更新就地收敛、`Ctrl+O` 详细视图、`ui.verbose`、`--plain/--no-color` 生效）。
2. 继续补 DiffCard/详情上限/Activity 与其余工具 stats；正式 golden/端到端和人工复核。
