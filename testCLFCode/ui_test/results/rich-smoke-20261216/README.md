# Rich UI 开发者 CUA 冒烟证据（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工复核签认；截图未脱敏前已人工确认无 API Key/canary。
- **构建**：Windows，Debug（VS18 多配置），`bin/Debug/CLFCode.exe`，基线 commit `6c9aa07` + V1-C 接线工作树；`VERSION` v0.13.1。
- **终端**：Windows Terminal（新窗口 `CLFCode UI smoke`），PowerShell 7 (`pwsh -NoExit`) 启动 `.\bin\Debug\CLFCode.exe`；真实 TTY（`uiResolution render_mode=rich`）。
- **环境**：当前会话 `NO_COLOR` 非空（长度1），因此启动日志 `UI display policy resolved: render_mode=rich color=off ...`，颜色路径未触发；rich 视图在无色下使用 ASCII fallback 前缀。
- **操作**：通过 CUA（窗口级 click/typeText/pressKey）输入并提交 2 条真实 local `deepseek-flash` 请求；未修改任何文件；`/exit` 后关闭窗口。
- **证据截图**：
  - `rich-reply.png`：第1轮，用户 `> 只回复OK，不要调用工具`；助手正文 `OK`（同一 rich 视图转录层）；底部状态栏正常。
  - `rich-read_file-tool.png`：第2轮，用户 `> 请用 read_file 工具读取 VERSION 文件，并只回复文件内容。`；工具卡 `[OK] read_file VERSION:1-1 · 1 行 · 9 B`（无障碍色下 ASCII `[OK]` 对应 ✓）；助手最终回复 `v0.13.1`。

## 观察（如实）

- 真实 rich 视图转录层已生效：User 前缀、Assistant 正文、typed read_file 正式摘要行均出现在终端；没有 legacy 的 "● read_file / ✓ read_file" 双份工具行。
- **残留混排**：legacy 的进度/思考输出仍写入终端基础内容缓冲（如 `● thought for 0s，1 工具 (read 1)…`、`↳ read_file(VERSION)` 与 `Thought for 0s …`）。这些基础行在快照里排在 rich 视图行之前，导致第二轮时进度摘要出现在第一轮用户消息上方（时间顺序观感异常）。这是已知接线局限，非正式 UX 通过；需后续把进度/思考纳入视图层或调整合并顺序。
- 颜色/主题、Ctrl+O、ui.verbose、活动条、DiffCard、plain 模式均未在本冒烟中验证/未接线。
