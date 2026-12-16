# `ui.color=always`（无 NO_COLOR 的真实 TTY）冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；`adb38dd`，本轮只更新文档/证据，无代码改动。
- **配置**：本地配置 JSON 深拷贝到 `%TEMP%` 临时文件仅设 `ui.color="always"`；临时 pwsh 脚本移除 `NO_COLOR` 后 `CLFCode --config <temp>` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke16 color always`；应用加载后删除 temp config/脚本（含凭据副本不入仓库/不进日志）。
- **日志**：`UI display policy resolved: render_mode=rich color=on activity_bar=on verbose=off`。
- **CUA**：local deepseek-flash 请求 `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` → 截图 `color-always-green-success.png`：工具卡为绿色 `✓ read_file VERSION:1-1 · 1 行 · 9 B`（G/R/B 视觉明确绿色；与之前 color-on-read_file.png 同色系）；最终 `v0.13.1`；`/exit` 正常退出回 PowerShell、窗口关闭；临时文件已删。

## 边界

- 这验证 always 在“stdout 为 TTY 且无 NO_COLOR”时开启 rich tone；没有单独真机验证 always+NO_COLOR 非空（代码策略为抑制，属单测范围）、`--no-color` CLI、非 TTY always、主题/浅深适配。
- 只实测 Success 绿；Warning 黄/Error 红/Muted 灰仍未逐色真实截图。
- 无正式 UI-M/golden/阶段 PASS。
