# ui.verbose=true 与 `/help` 真机开发者 CUA 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `e1a5484` + 本轮 `/help` 增 F2 快捷键提示（无行为逻辑变更）。
- **配置**：PowerShell 读取本地配置 JSON 深拷贝到 `%TEMP%` 临时文件，仅设 `ui.verbose=true`；`CLFCode --config <temp>` 启动；加载后即删 temp（含凭据副本未入仓库/未进日志）。日志：`UI display policy resolved: render_mode=rich color=off activity_bar=on verbose=on`。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke13 verbose`；NO_COLOR 非空 → rich color off；local deepseek-flash；CUA 操作。

## 实际观察

1. `verbose-read_file-inline.png`：CUA 请求 `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` 模型真实调用 `read_file`：
   ```
   > 请用 read_file 工具读取 VERSION 文件，并只回复文件内容。
   [OK] read_file VERSION:1-1 · 1 行 · 9 B
     {"content":"v0.13.1\n","success":true}
   v0.13.1
   ```
   **ui.verbose=true 已真实生效**：工具标题下自动内联缩进的已净化原始 summary JSON（`{"content":…,"success":true}`）；用户/助手仍紧凑，仅一段 `OK` 风格正文 `v0.13.1`；未出现第二份普通模式提示。
2. 随后 `/help`：`help-commandoutput-ordered.png` 显示 rich 中完整命令段（/exit、/help、/clear、/background、/subagent、/**tasks**、/plugin、/model、/vision、/computer、/mode、/config、/context、/skill、/history、/resume、/init、/version），命令输出被作为有序 CommandOutput 文本显示（`↓ 42 lines below` 为滚动提示）；SGR 强调被剥成普通文本，未重复/未回到全部 transcript 上方（此截图视图已自动滚到帮助区，banner 不在视口）。
3. `/exit` 正常退出回 PowerShell；窗口关闭。

## 边界

- verbose 真实只测 `read_file` 成功一次：inline 文本是原始 summary JSON（美化/分区仍是缺口）；未真机测 verbose 下失败工具、长输出硬换行、与 Ctrl+O 同开不重复（自动测试已覆盖后两项）。未真机测 `render_mode=legacy/plain`、`color=always|never`。
- `/help` 的 F2 新快捷键提示已写入源码并构建，但此截图视口落在命令列表，未截到快捷键段，故不把“视觉已看到 F2 行”记实测；未逐条滚完 /help 42+ 行。
- 无正式 UI-M/golden/阶段 PASS。
