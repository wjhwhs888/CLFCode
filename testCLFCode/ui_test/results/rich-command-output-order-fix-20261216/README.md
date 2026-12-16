# rich 命令响应顺序修复 — 真实 CUA 复测证据（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；本轮命令输出捕获+CommandOutput 块工作树（基线 `6598de8`）。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke10 cmdorder`，NO_COLOR → rich color off ASCII；local `deepseek-flash`。

## 实际观察

1. `tasks-before-turn.png`：启动后输入 `/tasks` → 输出 `没有正在运行的任务`（紧跟 banner/知识库之后，来源已是有序 CommandOutput 块）。
2. CUA 键入 `只回复OK，不要调用工具。` → rich 转录出现 `> 只回复OK，不要调用工具。`、`OK`。
3. `tasks-after-reply-then-tasks-ordered.png`：再次 `/tasks` → 画面从上到下为 banner/知识库 → 第一次 `/tasks` 输出 `没有正在运行的任务` → `> 只回复OK，不要调用工具。` → `OK` → 第二次 `/tasks` 输出 `没有正在运行的任务`。**命令响应按真实发生顺序穿插在对话时间线中**（修复前会全部跑到 transcript 上方）。
4. `/exit` 仍正常退出回 PowerShell，告别文案 `● 会话已保存。再见 — CLFCode` 在清空旧视图后可见；关闭窗口。

## 边界

- 仅 rich 新视图捕获；legacy 命令输出路径未改。`/help` 的 SGR 强调在转成 CommandOutput 文本行时被 strip 成普通文本（未真机验证 /help 外观）；命令输入回显仍不显示（与此前 rich 一致）。
- 仅真实复测 `/tasks`×2 与 `/exit`；`/clear`、`/resume`、`/help`、`/model` 等其它命令的输出捕获/重置只经通用代码路径与自动 adapter 测试，未逐条真机。
- 无正式 UI-M/golden/阶段 PASS。
