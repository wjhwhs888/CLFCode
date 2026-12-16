# `ui.color=never`（即使移除 NO_COLOR）真实 TTY 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；`b2c246a`，本轮仅文档/证据（config README 边界补充另提）；无代码改动。
- **配置**：本地配置 JSON 深拷贝到 `%TEMP%` 临时文件仅设 `ui.color="never"`；临时 pwsh 脚本先 `Remove-Item Env:NO_COLOR` 再启动 `CLFCode --config <temp>`；应用加载后删除 temp config 与脚本（含凭据副本不入仓库/不进日志）。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke15 color never`；local deepseek-flash；CUA。
- **日志**：`UI display policy resolved: render_mode=rich color=off activity_bar=on verbose=off`（NO_COLOR 已移除仍 off，证明 never 覆写 auto）。

## 实际观察

- `color-never-plain-success.png`：CUA 请求真实 `read_file VERSION` → 工具卡显示 **`[OK] read_file VERSION:1-1 · 1 行 · 9 B`**：ASCII `[OK]` fallback、无绿色 ✓/SGR tone；用户行 `> 请用…` 默认色、最终 `v0.13.1`。
- `/exit` 正常退出回 PowerShell、窗口关闭；临时配置/脚本已删除。
- 对照此前后移除 NO_COLOR 的 color auto→on 冒烟（`color-on-read_file.png`）：auto+无 NO_COLOR 显示绿色 ✓ read_file；never 即便无 NO_COLOR 仍走无色 rich tone/ASCII。

## 观察/边界

- **`color=never`/colorEnabled=false 只关闭新 rich tone 注入与改用 ASCII fallback；既有 FTXUI chrome（banner 青色、底部状态栏彩色模型/目录/模式等）仍由现成组件显式着色**。因此截图并非整屏单色；这是实际观察，不宣称“never 全屏无颜色 PASS”。
- 未实测 `color=always`（无 NO_COLOR 时预期 on，但 NO_COLOR 非空策略永远抑制）；未测 `--no-color` CLI；Warning/Error/Muted 逐色未真机。
- 无正式 UI-M/golden/阶段 PASS；90 项未整体回填。
