# UI 界面信息显示优化 — V1-C rich 进度混排修正验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `c5fc902`（V1-C rich 接线第一阶段）
- **触发**：上一批真实 TTY 冒烟观察到 legacy 批量进度摘要 `● thought for 0s，1 工具… / ↳ read_file(VERSION)` 写入终端基础内容缓冲，`contentSnapshot` 先基础后 view 导致第二轮进度出现在第一轮用户消息上方。
- **状态**：**rich 模式下 legacy `finishProgress` 批量摘要混排已修复；自动测试 + 第二次真实 TTY CUA 冒烟确认。** 仍非正式 UI-M/V1 阶段验收。

## 一、修改

- `CLFTerminal`：
  - 新增 `std::atomic<bool> m_richViewEnabled{false}` 与 `setRichViewEnabled(bool)` / `isRichViewEnabled()`。
  - `finishProgress(summary)`：当 `m_richViewEnabled` 为 true 时**不再**把 `summary` 经 `emitContent` 写入基础内容缓冲（仅清空 `m_progressLines` 并请求刷新）；legacy 模式保持原行为逐字不变。
- `CLFViewTerminalAdapter`：
  - 构造时 `terminal->setRichViewEnabled(true)`；析构时恢复 false（不影响 legacy/其他实例）。
  - 这样每个工具卡只由 Projector 正式摘要行呈现，不再叠加 legacy 批量摘要；tool 期间 `showProgress` 临时行仍在 progressLines（现有 ReplView 独立显示），完成后清除。
- 未改 Projector/Renderer 的块内容；未改 legacy adapter；未改任何工具结果模型可见内容。

## 二、自动验证

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 接线测试（扩写） | `.\bin\Debug\qa_CLFViewTerminalAdapter.exe` | **PASS — 4 tests / 36 asserts**，exit 0（原 3/29） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **79/79 passed，11.99s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增用例：`rich 模式 finishProgress：抑制 legacy 批量摘要入基础缓冲、清 progress；析构恢复标志；legacy 仍写`——
- adapter 存在时 terminal.isRichViewEnabled()==true；`showProgress({...})` 后 `finishProgress("● thought ...\n ↳ read_file(VERSION)\n")`：`contentSnapshot().lines` 为空、progressLines 为空（摘要被抑制但 progress 正常清）。
- adapter 析构后标志恢复 false。
- 独立 legacy terminal 的 finishProgress 摘要照旧写入 lines（原行为回归）。

## 三、真实 TTY 第二次 CUA 冒烟（开发者）

- 新 Windows Terminal 窗口 `CLFCode UI smoke2`，pwsh 启动 `bin\Debug\CLFCode.exe`；仍为 local `deepseek-flash`、`NO_COLOR` 非空→`render_mode=rich color=off`（无色 ASCII fallback）。
- 输入 `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。`（CUA 窗口级 click/typeText/pressKey）。
- 观察结果（`testCLFCode/ui_test/results/rich-smoke-20261216/rich-order-fixed.png`）：
  - 屏幕仅显示 banner/知识库，随后 `> 请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` → 工具卡 `[OK] read_file VERSION:1-1 · 1 行 · 9 B` → 最终回答 `v0.13.1`。
  - **不再出现** `● thought for 0s，1 工具 (read 1)…`、`↳ read_file(VERSION)` legacy 批量摘要，顺序不再倒置。
  - 仍显示现有 ReplView thinking 区的一行折叠摘要 `Thought for 0s · … (ctrl+t 展开)`（位于 view 行之后）——这是既有 Ctrl+T 思考显示，不属于 transcript 块；完整思考仍 Ctrl+T。是否默认隐藏归后续 Ctrl+O/verbose 接线讨论。
  - `/exit` 正常退出回 PowerShell，关闭窗口。证据目录 README 已更新。

## 四、未做 / 不宣称

- 颜色路径仍未实测（本次环境 NO_COLOR 非空）；Ctrl+O 全局详细切换/ui.verbose/活动条/DiffCard/详情 256KiB 上限/plain renderer 均未接。
- 思考折叠摘要仍按 legacy ReplView thinking 区显示在 rich 视图之后；未纳入 Projector/Store/Renderer。
- 其他工具 stats（search/list/web）、write diff facts、typed warnings、safeInput 未填；`factsComplete` 仍 false。
- 仅 1 条 prompt 的开发者冒烟，不是正式 UI-M 人工签认；正式 90 项未整体回填 PASS；不宣称 V1 阶段完成。

## 五、下一步

Ctrl+O 全局详细视图 + ui.verbose；颜色路径/主题与 `--no-color` 实测；plain renderer 与非 TTY；DiffCard/详情上限/Activity；补齐其余工具事实与正式自动化/人工签认。
