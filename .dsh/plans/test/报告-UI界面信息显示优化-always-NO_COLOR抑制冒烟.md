# UI 界面信息显示优化 — `ui.color=always` + `NO_COLOR` 非空抑制优先级真机冒烟

- **日期**：2026-12-16
- **基线**：v0.13.1；`e142478`，无代码改动
- **依据**：设计 v1.2 §六 6.2/§13.7 颜色决策（NO_COLOR 优先）；补全 always 的未测分支
- **结论**：**TTY 中 NO_COLOR 非空且 config color=always → 日志 color=off，真实 read_file 卡片走 ASCII `[OK]` 无绿色 tone。** NO_COLOR 抑制优先于 always。

## 一、实际执行
- `%TEMP%` 临时配置由本地副本仅设 `ui.color="always"`；保留会话 `NO_COLOR`；`CLFCode --config temp` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke17 always nocolor`；加载后即删 temp。
- 日志：`render_mode=rich color=off activity_bar=on verbose=off`。
- CUA local deepseek-flash `read_file VERSION` → `always-plus-nocolor-uses-ascii.png`：`[OK] read_file VERSION:1-1 · 1 行 · 9 B`（非绿色 ✓），最终 v0.13.1；`/exit` 正常退出、窗口关闭。
- 对照：always+无NO_COLOR → color=on/绿色 ✓（`rich-color-always-smoke-20261216`）；auto/never 已各自实测。颜色决策主要组合已真机覆盖。
- 证据目录 `testCLFCode/ui_test/results/rich-color-always-nocolor-smoke-20261216/`（README+1png）。

## 二、边界/未做
- 仅 Success 绿/无绿色对比观察；Warning/Error/Muted 逐色、主题/浅深无障碍未测；`--no-color` CLI、非TTY always 未真机；既有 FTXUI chrome 显式颜色不随 color off 关闭（前已记录）。
- 无代码改动沿用 `e142478` 全量 ctest 84/84 12.03s、v0.13.1；无正式 UI-M/golden/阶段 PASS；90项未整体回填。

## 三、下一步
剩余轮次做最终状态核对；如需继续实现优先 plain/完整 DiffCard/详情、progress observer/typed notice tap、正式测试签认。
