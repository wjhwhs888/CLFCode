# UI 界面信息显示优化 — 真实取消 subagent 的 typed Cancelled 通知真机（color-on）

- **日期**：2026-12-16（Round50）
- **基线**：v0.13.1；`7b16113`，本轮仅补真机证据/文档，无代码改动。
- **依据**：§13.6 取消终态进入 typed tap；`✓/✗/⏹` 状态图标；autoWake不依赖；Round49前述“Cancelled仅自动未真机”缺口。
- **结论**：**真实运行中 subagent 被 `/subagent kill <id>` 取消→Manager终态 tap 入队→rich Custom泵 drain→独立 SubagentNotice（Warning黄，标题 `⏹ 子任务结果 · cancelcheck · 已取消 · 29s`，正文 `已取消(kill)` Muted灰）实际可见；无 legacy `⤷` 重复行，无父模型自动新答复，活动条消失。** 取消 typed tap 的代码路径首次真机确认。

## 实际执行
- 临时配置副本仅 `ui.color="always"`，脚本Remove NO_COLOR后启动；日志 `render_mode=rich color=on activity_bar=on verbose=off`；temp config/script已删；local deepseek-flash，无新代码。
- CUA真实请求父代理派发 `cancelcheck`，子代真实调用 execute_command `powershell … Start-Sleep -Seconds 45; Write-Output NEVER_EXPECTED`；父先 waiting，底部 ActivityBar `⚡ 子代理 1`。
- `/subagent list` 真实显示 `▶ sub-d7259e4a · cancelcheck · Running · depth 1 · 17s`（权威taskId）。
- `/subagent kill sub-d7259e4a` → 命令响应 `已请求取消 sub-d7259e4a`。随即屏幕出现 typed取消通知（`cancelled-typed-notice-color-on.png`）：
  ```
  ⏹ 子任务结果 · cancelcheck · 已取消 · 29s
    已取消(kill)
  ```
  标题为Warning黄/金色（Success绿不同），首图标在Windows Terminal呈蓝边小方块状（⏹在此终端的具体glyph），正文一行Muted灰；无raw JSON/无legacy `⤷ 子任务 …`重复行；活动条消失；之后无新父模型答复。`/exit`正常保存退出回PowerShell，窗口关闭。
- 证据 `testCLFCode/ui_test/results/rich-typed-cancel-smoke-20261216/`（README+1png）。

## 本轮核验边界（如实）
- 真机已覆盖 typed通知 Completed（NO_COLOR on/off、color-on标题绿正文灰、autoWake off next input交付）与现在 Cancelled（color-on Warning黄、Muted正文、无自动新答复）；**Failed（✗红色/失败原因）仍未真机**，仅纯Renderer/Store自动。
- Cancelled NO_COLOR `[STOP]` fallback未单独真机截图，纯Render自动覆盖；`⏹` glyph在不同终端/字体宽度表现未跨环境验证；不把蓝边小方块宣称为理想图标观感。
- 本轮仅用 `/subagent list` legacy捕获取得id，非typed通知路径；真实取消timing后仍在活动快照中移除/clear；未覆盖并发多通知、重试重复、resume重放、tap压力。
- 本轮无代码改动；Round49同一代码树全量ctest **84/84 passed，11.66s**、v0.13.1继续有效；无正式UI-M/golden/90项整体回填/阶段PASS。

## 下一步
可补 Failed真实触发/并发顺序/resume等；最终清点仍缺项并诚实收口（目标未完成）。
