# `ui.color=always` + `NO_COLOR` 非空：抑制优先级真机冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；`e142478`，无代码改动。
- **配置/环境**：本地配置 JSON 深拷贝到 `%TEMP%` 临时文件仅设 `ui.color="always"`；**不**移除当前会话 `NO_COLOR`（非空长度1）；`CLFCode --config temp` 于 Windows Terminal 新窗口 `CLFCode UI smoke17 always nocolor` 启动；加载后立即删除 temp（含凭据副本未入仓库/未进日志）。
- **日志**：`UI display policy resolved: render_mode=rich color=off activity_bar=on verbose=off`——即使 config always 且 TTY，NO_COLOR 仍优先使 color=off。
- **截图**：`always-plus-nocolor-uses-ascii.png`：真实 local deepseek-flash `read_file VERSION` → `[OK] read_file VERSION:1-1 · 1 行 · 9 B`（ASCII fallback、无绿色 tone），最终 `v0.13.1`；`/exit` 正常退出回 PowerShell、窗口关闭；temp config 已删。

## 边界
- 只测 TTY+NO_COLOR 非空+always；结合前批 always 无 NO_COLOR → color=on 绿色 ✓，说明 NO_COLOR 覆盖 always；既有 FTXUI banner/状态栏显式颜色仍存在（与此前 never 观察一致），不是整屏无色。
- 未测 `--no-color` CLI、非TTY always、Warning/Error/Muted逐色/主题无障碍。无正式 UI-M/golden/阶段 PASS。
