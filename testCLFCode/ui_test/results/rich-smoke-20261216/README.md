# Rich UI 开发者 CUA 冒烟证据（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工复核签认；截图未脱敏前已人工确认无 API Key/canary。
- **构建**：Windows，Debug（VS18 多配置），`bin/Debug/CLFCode.exe`，基线 commit `6c9aa07` + V1-C 接线工作树；`VERSION` v0.13.1。
- **终端**：Windows Terminal（新窗口 `CLFCode UI smoke`），PowerShell 7 (`pwsh -NoExit`) 启动 `.\bin\Debug\CLFCode.exe`；真实 TTY（`uiResolution render_mode=rich`）。
- **环境**：当前会话 `NO_COLOR` 非空（长度1），因此启动日志 `UI display policy resolved: render_mode=rich color=off ...`，颜色路径未触发；rich 视图在无色下使用 ASCII fallback 前缀。
- **操作**：通过 CUA（窗口级 click/typeText/pressKey）输入并提交 2 条真实 local `deepseek-flash` 请求；未修改任何文件；`/exit` 后关闭窗口。
- **证据截图**：
  - `rich-reply.png`：第1轮，用户 `> 只回复OK，不要调用工具`；助手正文 `OK`（同一 rich 视图转录层）；底部状态栏正常。
  - `rich-read_file-tool.png`：第2轮，用户 `> 请用 read_file 工具读取 VERSION 文件，并只回复文件内容。`；工具卡 `[OK] read_file VERSION:1-1 · 1 行 · 9 B`（无障碍色下 ASCII `[OK]` 对应 ✓）；助手最终回复 `v0.13.1`。
  - `color-on-read_file.png`：后续颜色路径冒烟窗口 `CLFCodeColorSmoke`（子进程移除 `NO_COLOR`；日志 `UI display policy resolved: render_mode=rich color=on ...`）：同一 read_file 单轮显示 `> …`、绿色 `✓ read_file VERSION:1-1 · 1 行 · 9 B`、`v0.13.1`。发现并修正 `buildStyledLine` 原只映射 31/36/90/96、缺 32/33 → 首轮 color=on 仍无色；补 32→Green、33→Yellow 后复测成功。
  - `ctrl-o-detailed.png`：第三次窗口 `CLFCode UI smoke3`，read_file 单轮完成后按 `Ctrl+O`：rich transcript 切到 detailed——工具卡下出现缩进的 copyText（当前为原始 summary JSON `{"content":"v0.13.1\n","success":true}`，尚未美化成分区详情）。
  - `ctrl-o-compact-restored.png`：再按 `Ctrl+O` 恢复 compact（截图哈希与切换前 `805b1441…` 相同）：`[OK] read_file VERSION:1-1 · 1 行 · 9 B` 与 `v0.13.1`，无重复块。
  - `rich-order-fixed.png`：后续修复后的新窗口（`CLFCode UI smoke2`）单轮 read_file 请求：只显示 `> 请用 read_file…`、`[OK] read_file VERSION:1-1 · 1 行 · 9 B`、`v0.13.1` 与底部折叠思考摘要；不再出现 legacy `● thought … / ↳ read_file(VERSION)` 行，时序正常。

## 观察（如实）

- 真实 rich 视图转录层已生效：User 前缀、Assistant 正文、typed read_file 正式摘要行均出现在终端；没有 legacy 的 "● read_file / ✓ read_file" 双份工具行。
- **残留混排（首版观察到，已在后续修复）**：首版 legacy 的进度摘要 `● thought for 0s，1 工具… / ↳ read_file(VERSION)` 仍写入基础内容缓冲并排在全部 view 行之前，第二轮时出现在第一轮用户消息上方。修复：`CLFTerminal::setRichViewEnabled`（由 `CLFViewTerminalAdapter` 构造设置/析构恢复）使 `finishProgress` 在 rich 模式只清 progress、不追加 legacy 批量摘要。`rich-order-fixed.png` 为修复后新窗口实测：该轮界面元素顺序正常。折叠思考摘要行仍由 ReplView 既有 thinking 区在 view 行后显示（完整思考仍 Ctrl+T），属现有行为，未纳入本次修复。
- 颜色/主题、Ctrl+O、ui.verbose、活动条、DiffCard、plain 模式均未在本冒烟中验证/未接线。
