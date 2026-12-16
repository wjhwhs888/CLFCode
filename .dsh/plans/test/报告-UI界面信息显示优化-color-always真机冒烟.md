# UI 界面信息显示优化 — `ui.color=always`（无 NO_COLOR TTY）真机冒烟

- **日期**：2026-12-16
- **基线**：v0.13.1；`adb38dd`
- **依据**：设计 v1.2 §六 6.2/§13.7 颜色决策；补全 always 配置真机边界
- **结论**：**TTY 无 NO_COLOR + config color=always → 日志 color=on，真实 read_file 工具卡显示绿色 ✓ read_file…；/exit 正常。** 非阶段验收。

## 一、实际执行
- `%TEMP%` 临时配置副本仅 `ui.color="always"`；临时脚本移除 NO_COLOR 后启动 `CLFCode --config temp`；应用加载后即删 temp/脚本（未入仓库/未进日志）。
- 日志：`render_mode=rich color=on activity_bar=on verbose=off`。
- CUA 真实 local deepseek-flash 请求 `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` → `color-always-green-success.png` 显示绿色 `✓ read_file VERSION:1-1 · 1 行 · 9 B`，最终 `v0.13.1`；`/exit` 正常回 PowerShell、关闭窗口。
- 对照：`color=never` 无 NO_COLOR → color off/[OK] 无绿色（另一报告）；`auto` 无 NO_COLOR → color on/绿色 ✓（前批 `rich-smoke-20261216/color-on-read_file.png`）。三种已实测路径符合预期。
- 证据 `testCLFCode/ui_test/results/rich-color-always-smoke-20261216/`（README+1png）。

## 二、边界/未做
- 仅 TTY 无 NO_COLOR 的 always；未单独真机 always+NO_COLOR 非空（策略抑制）、`--no-color` CLI、非 TTY always/always in非交互、主题/浅深对比无障碍。
- 仅 Success 绿实际截图；Warning 黄/Error红/Muted灰未逐色真机（映射代码/自动测试既有）。无代码改动沿用 `adb38dd` ctest84/84 11.79s、v0.13.1。无正式 UI-M/golden/阶段 PASS；90项未整体回填。

## 三、下一步
Plain/完整 DiffCard/详情、progress observer/typed notice tap、正式测试与签认。
