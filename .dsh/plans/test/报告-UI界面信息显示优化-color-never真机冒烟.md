# UI 界面信息显示优化 — `ui.color=never`（无 NO_COLOR）真实 TTY 边界冒烟

- **日期**：2026-12-16
- **基线**：v0.13.1；`b2c246a`
- **依据**：设计 v1.2 §六 6.2/§13.7 颜色决策；补足前一阶段“color never 真机组合未做”缺口（仅 never，不宣称 always）
- **结论**：**在移除 NO_COLOR 的 TTY 上，`ui.color=never` 仍解析 `color=off`：rich 工具卡用 ASCII `[OK]`、无绿色 tone。但既有 FTXUI chrome/banner/状态栏仍有显式颜色，不说“整屏无色 PASS”。**

## 一、实际执行

- 临时 `%TEMP%` 配置由本地配置副本仅设 `ui.color="never"`；临时脚本 `Remove-Item Env:NO_COLOR` 后 `CLFCode --config temp` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke15 color never`；应用加载后 temp config/脚本即删（不入仓库/不打日志）。
- 日志：`UI display policy resolved: render_mode=rich color=off activity_bar=on verbose=off`。
- CUA 真实 local deepseek-flash 请求 read_file VERSION → 截图 `color-never-plain-success.png`：
  `[OK] read_file VERSION:1-1 · 1 行 · 9 B`（ASCII fallback；非绿色 ✓）；用户行默认色；最终 `v0.13.1`。
- `/exit` 正常退出回 PowerShell、关闭窗口。
- 对照前批 `color-on-read_file.png`：移除 NO_COLOR + color auto → `color=on` 显示绿色 ✓。本次同条件但 config never → off/ASCII，验证配置边界。
- 证据 `testCLFCode/ui_test/results/rich-color-never-smoke-20261216/`（README+1png）。

## 二、重要局限

- **不是全屏单色**：colorEnabled=false 仅关闭新 rich view tone（adapter colorize/ASCII符号 fallback）；FTXUI 既有 banner 青色与底部状态栏彩色等 explicitly colored 控件不受此开关影响。截图可见青色 CLFLogo、状态栏彩字；因此 `color=never` 的“全界面无色”不能写 PASS，只是 rich tone 关闭。config README 将同步注明此边界。
- 未真机 `color=always`、`--no-color` CLI、`render_mode=legacy/plain`、Warning/Error/Muted逐色；仅 Success 绿 auto-on 与 Success off never。
- 无代码改动；沿用 `b2c246a` 全量 ctest 84/84 11.79s、v0.13.1。无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 三、下一步
文档边界修正、plain/完整 DiffCard/详情、progress observer/typed notice tap、正式测试签认。
