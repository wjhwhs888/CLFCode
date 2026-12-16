# 写 diff 尾换行计数修复 — 真实 CUA 复测证据（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug，`bin/Debug/CLFCode.exe` v0.13.1；起始 `143a8cb` + 本轮根因修复（`CLFDiff.cpp splitLines`）。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke6 eolfix`，pwsh 启动；NO_COLOR 非空 → rich color=off ASCII `[OK]`；local `deepseek-flash`。
- **操作**：CUA 两轮真实 `write_file`（local `deepseek-flash`），scratch 位于 `testCLFCode/ui_test/tmp/rich-diff-eol-smoke/`（测试后删除，未提交）：
  1. 请求创建 `new.txt` 内容第一行 alpha、第二行 beta。实际写入 10 字节 `alpha\nbeta`（无尾换行）→ rich compact 显示 `…new.txt · +2 -0 · 1 hunk`。Ctrl+O 后 detailed 中 new.txt 显示 `⎿ +2 -0 in 1 hunk / @@ -1 +1 @@ / 1 + alpha / 2 + beta`，无第3个空行。
  2. 明确请求创建 `newline.txt`，严格 11 字节：alpha 换行、beta 换行（第二行末尾也保留换行）。实际文件字节 `alpha\nbeta\n` = **11 字节，两行** → rich compact 显示 `[OK] write_file testCLFCode/ui_test/tmp/rich-diff-eol-smoke/newline.txt · +2 -0 · 1 hunk`（修复前同内容实测报 +3 -0）。
- **截图**：
  - `write-diff-fixed-compact.png`：两轮 compact 均 +2 -0 · 1 hunk。
  - `write-diff-fixed-ctrl-o-detailed.png`：Ctrl+O detailed，两文件 diff 预览都只有 `1 + alpha`、`2 + beta` 两行，无 `3 +` 幽灵行；最终 `done`；随后 `/exit` 正常、关闭窗口。

## 结论（开发者冒烟）

- 尾换行幽灵计数在真实写文件链路（PreparedCall preview→ToolOutcomeMeta facts→Projector→rich TUI）已修复并由 11 字节尾换行文件复测确认 +2。
- 截图仍为无色/ASCII fallback；DiffCard 仍非最终设计（旧预览文本 Muted，无阈值/折叠/着色/专用复制）；无正式 UI-M/golden/阶段 PASS。
