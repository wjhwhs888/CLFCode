# `activity_bar=false` 配置边界真实 CUA 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `c4ae5db`（ui 配置文档），本轮无代码改动。
- **配置**：通过 `--config <临时文件>` 启动；临时文件由本地配置副本在 `%TEMP%` 生成，只改 `ui.activity_bar=false`（含本地凭据副本仅用于启动，应用加载后立即删除，未入仓库/未打日志；本证据不含该文件）。启动日志确认：`UI display policy resolved: render_mode=rich color=off activity_bar=off verbose=off`。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke12 cfg`；NO_COLOR 非空 → rich color off；local deepseek-flash；CUA 操作。

## 实际观察

1. `active-bar-hidden.png`：真实请求模型调用 `subagent`（description `barchk`，子代理执行 `Start-Sleep -Seconds 10`）→ 父回合 `dispatched`；此刻**底部没有 `⚡ 子代理 … F2 查看` ActivityBar**。
2. `active-f2-still-works.png`：随即按 F2 → 在无 ActivityBar 的同时，面板仍显示真实 active 项 **`barchk · 运行中 · 7s`**。证明 `activity_bar=false` 只隐藏摘要条，F2 读取同一 Hub 快照不受影响。
3. `completed-f2-empty.png`：约 12s/8011 tok 后既有完成通知与 autoWake 父最终答复正常；无 bar；仍开着的 F2 面板自动显示 `没有正在运行的任务`。
4. 按 F2 关闭面板；`/exit` 正常退出回 PowerShell、窗口关闭；临时配置已删除。

## 边界

- 只实测 `activity_bar=false` 单子代理；未真机同测 `/tasks`（实现同一 provider）或后台任务在此配置；`render_mode=legacy/plain/color=always|never/verbose=true` 真机仍未做。
- 无正式 UI-M/golden/ACT-08/阶段 PASS。
