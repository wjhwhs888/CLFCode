# UI 界面信息显示优化 — V1-C Rich 接线第一阶段验证报告（部分完成，首次真实 TTY 可见）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `6c9aa07`（V0/V1-A/V1-B/V1-C 纯 Renderer 已入库）
- **依据**：设计 v1.2 §2.1/§3.1–§3.4/§13.3–§13.7；测试 v1.0 UI-DET/REN/E2E 的初段接线
- **状态**：**rich 视图接线第一阶段已实现，`auto` 交互 TTY→rich 时真实终端已显示视图形转录（CUA 开发者冒烟）。** 仍是部分完成：无 Ctrl+O/verbose/颜色主题/活动条/DiffCard/plain；有 legacy 进度行混排已知局限；不宣称 UI-M/正式 golden/阶段验收。

## 一、实现

### 1. `CLFTerminal` rich 视图转录层（不破坏 legacy 内容缓冲）
- 新增 `setViewTranscript(vector<string>)` / `clearViewTranscript()` / `viewTranscriptLineCount()`；成员 `m_viewLines`。
- `contentSnapshot()` 返回 `m_contentBuffer`（banner/斜杠命令/legacy 非转录输出）**后接** `m_viewLines`，lineStyles 对齐补零；ReplView 既有折行/选区/复制/ANSI 分段解析路径原样复用（view 行可含受控 SGR，由 addRow parse）。
- `clearContent()`（启动重置）同时清 view 层；set/clear 后 `requestRefresh()`。

### 2. 新 `CLFViewTerminalAdapter`（`src/CLFTUI/CLFViewTerminalAdapter.*`）
- 订阅 `CLFEventBus` Lossless + Coalescing；mutex 串行 onEvent。
- 每条领域事件：`CLFUiProjector.project(ev)` → 0..N `CLFViewEvent` → `CLFViewStore.apply` → 重新 `CLFViewRenderer::render(m_store, options)` 整份快照 → 转字符串行 → `terminal->setViewTranscript(lines)`（整体替换，不是追加——同块就地收敛/流式替换不重复）。
- options：`width=CLFTerminal::getTerminalWidth()`（<=0 fallback 80）、`detailed=false`（Ctrl+O 未接）、`asciiSymbols=!colorEnabled`。
- `colorize(tone)`：仅 `colorEnabled && CLFAnsi::isEnabled()` 时包裹受控 SGR：Success/Added=32 绿、Warning=33 黄、Error/Removed=31 红、Muted/Context=90 灰、Normal 无码；无色原样。
- `reset()`：清 projector/store + terminal view 层。

### 3. Legacy adapter `suppressTranscript` 开关（默认 false，旧调用零变化）
- `CLFTerminalEventAdapter` 构造新增尾参 `suppressTranscript=false`；为 true 时：
  - 仍处理：状态计时器（TurnStarted/Finished/Interrupted/TurnFailed 停表）、ConfirmRequested 交互回复、History 重放折叠块、ReasoningDelta/ThinkingCleared（思考区独立）、StatusChanged。
  - 抑制转录文本：ContentDelta、TurnError、ToolStarted header、ToolFinished 的 warning/displayError/displayResult/images placeholder、DiffPreview、TurnFinished 的 todos/worked/emitText 文本、Interrupted 的 `⏹ 已中断` 行（仅 clearThinking + statusKind Warn）。
- 原有 qa_CLFTerminalEventAdapter 15/64 回归通过（默认 false 路径不变）。

### 4. `CLFRepl` / `main` 接线
- `CLFRepl` 构造尾参 `richView=false, colorEnabled=false`（默认 false，所有既有 qa/直接调用保持 legacy）。
- `richView && dynamic_cast<CLFTerminal*>(m_output)!=nullptr` 才启用：legacy adapter `suppressTranscript=true` + 创建 `CLFViewTerminalAdapter`；非 CLF 输出（mock）即使 richView=true 也不抑制（安全）。
- rich 模式抑制直接写入 legacy 缓冲的重复转录：`submit` 用户输入 `❯ ...timestamp` 回显、`● CLFCode:` 头、主线/后台/子代理 synthetic 的 response echo、轮末空 `\n`；`/clear`、带参 `/resume`、`/exit` 在 dispatcher handled 后 `m_viewAdapter->reset()`。
- `main` 将 `resolveUi` 的有效 `render_mode==Rich` 与 `m_colorEnabled` 传入 `CLFRepl`。**交互 TTY 默认 auto→rich 现在真正走新视图转录层**；显式 legacy/plain 仍未切新路径（plain renderer 未接，保持 legacy；这是与设计 V1 的差距）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0（仅既有 getenv 等告警） |
| 新接线测试 | `.\bin\Debug\qa_CLFViewTerminalAdapter.exe` | **PASS — 3 tests / 29 asserts**，exit 0 |
| 相关回归 | `qa_CLFReplBackground` 8 tests/126 asserts；`qa_CLFTerminalEventAdapter` 15 tests/64 asserts | PASS，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **79/79 passed，11.73s**，exit 0（原 78 + 新 1；AB-10 本批未复现） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFViewTerminalAdapter` 覆盖：
- bus→projector→store→renderer→CLFTerminal view 层：TurnStarted 用户行 `> hello`（colorEnabled=false→ASCII）；两段 delta 在同块追加 `你`→`你好`；TurnFinished final `你好\n世界` 整体替换为两行、旧流式不重复；store 块数 2；终态后 delta 不变；reset 清空 view/store。
- typed read_file：ToolStarted `⋯ read_file a.txt` → ToolFinished 无色 ASCII 行 `[OK] read_file a.txt:1-2 · 2 行 · 10 B`；TransientStatus TurnError → 末尾出现 `  ⚠ retry 1/3` 且不新增块；成功 final 清瞬态。
- legacy suppressTranscript 单挂时不写 lines（Interrupted 仍设 statusKind Warn）；legacy suppress + rich adapter 同挂时仅一份 rich 输出（`only-once` 恰一次）。

## 三、真实 TTY 开发者 CUA 冒烟（非正式人工验收）

- Windows Terminal 新窗口，pwsh 启动 `bin\Debug\CLFCode.exe`；日志 `UI display policy resolved: render_mode=rich color=off activity_bar=on verbose=off`（当前会话 `NO_COLOR` 非空，故色码关闭并走 ASCII fallback）。
- CUA 真实键入 local `deepseek-flash`：
  1. `只回复OK，不要调用工具` → 终端 rich 视图显示 `> 只回复OK，不要调用工具` 与助手 `OK`。
  2. `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` → 显示 `> ...`、工具卡 `[OK] read_file VERSION:1-1 · 1 行 · 9 B`（无色 ASCII 映射 ✓→[OK]）、最终回答 `v0.13.1`；无 legacy 双份 ✓/✗ 工具行。
- CUA `/exit` 正常退出回 PowerShell，关闭窗口。截图/说明：`testCLFCode/ui_test/results/rich-smoke-20261216/`（`rich-reply.png`、`rich-read_file-tool.png`、README.md）。
- **已知局限（冒烟观察到，不记 PASS）**：
  - legacy 进度摘要/thinking 仍写入基础内容缓冲（`● thought for 0s，1 工具…`、`↳ read_file(VERSION)`、`Thought for 0s…`）；`contentSnapshot` 先基础后 view 使第二轮进度行出现在第一轮用户消息上方，时序观感异常。需要后续把 progress/thinking 纳入视图层或调整合并策略。
  - 颜色路径未实测（NO_COLOR=1）；无 Ctrl+O/详细、ui.verbose、activity_bar、DiffCard、256KiB 详情上限、plain 模式；历史回放仍走 legacy 折叠块，不在 rich 视图。
  - 仅 2 条真实 prompt 的开发者冒烟，未做正式 UI-M-UX-01..08 人工签认；不把截图当 golden/自动 PASS。

## 四、未做 / 不宣称

- Ctrl+O 全局详细视图与锚定/滚动、ui.verbose、主题/no-color 实际颜色路径、活动条/F2//tasks、DiffCard、详情复制/上限、通知类型化渲染、Activity/PRG/SUB/JOB 未完成。
- `--plain`/非 TTY plain renderer 尚未接（有效 `render_mode=plain` 仍走 legacy；仅 rich 生效）；`--no-color` 已影响 rich colorize 但未单独实测。
- 其他工具 stats（search/list/web）、write diff facts、typed warnings、safeInput 未填；`factsComplete` 仍 false。
- 进度/思考仍 legacy 混排在 rich 视图之前（上述已知局限）；未做真实压力/长会话/窗口 resize/CJK 边界人工核验。
- 正式 90 项未整体回填 PASS；不宣称 V1 完成或 UI-M 签认；无提交 release/版本变更（仍 v0.13.1 工作线）。

## 五、下一步

修整接线已知局限（progress/thinking 纳入视图或顺序处理、/clear 等状态、颜色路径 smoke）→ Ctrl+O 详细切换/ui.verbose → plain renderer/非 TTY → DiffCard/详情上限/Activity → 正式自动化与人工签认。
