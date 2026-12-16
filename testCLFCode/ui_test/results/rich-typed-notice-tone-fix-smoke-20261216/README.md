# 类型化通知 color-on 正文tone修复复测（smoke27）

- **性质**：开发者 CUA 冒烟，非正式 UI-M。
- **构建**：Windows Debug v0.13.1 `7712d23` + Round49正文Muted修复代码；起始配置本地副本临时 `%TEMP%` 仅 `ui.color="always"`，脚本移除NO_COLOR后 `--config temp`；日志 `render_mode=rich color=on activity_bar=on verbose=off`；temp/script 已删。
- **真实**：默认autoWake on，local deepseek-flash `subagent tonecheck` → `execute_command powershell Sleep1 → TONE_OK`。
- `typed-notice-title-green-body-muted.png`：实际新增 `✓ 子任务结果 · tonecheck · 完成 · 2s · 7946 tok` **标题绿色**，下方“命令执行成功…”及编号正文为**灰色/非绿色**（与修复前全绿对照）；父最终done；`/exit`正常、窗口关。证明正文不再继承标题Success绿；不是对标题/正文做像素数值测量，仅开发者彩色截图目视。
