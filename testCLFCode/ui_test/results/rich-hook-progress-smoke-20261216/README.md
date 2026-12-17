# scheduler started/finished 驱动的真实 progress 复验（Round61 smoke33）

- **性质**：开发者 CUA 冒烟，非正式UI-M。
- **构建**：Windows Debug v0.13.1；`72bd7c6`文档HEAD + 本轮多工具逐步进度生产代码（CLFToolScheduler optional callback/AgentLoop batch progress）。
- **环境**：默认本地配置rich/NO_COLOR/verbose off/autoWake true；local deepseek-flash；Windows Terminal smoke33 hookprogress；无临时配置。

## 实际观察
- 真实父调用 subagent `hookcheck`（子代execute_command powershell Sleep12→HOOK_PROGRESS_OK），父waiting，ActivityBar子代理1。
- `waiting-model-round2-hook.png`：按F2实际显示
  ```
  ● 活动任务（F2 关闭）
  hookcheck · 运行中 · 12s · 等待模型 · 第 2 轮 · 最近活动 0s 前
  ```
  与之前仅单工具手工before/after通知不同，本轮生产路径已改为scheduler实际handler started/finished回调驱动；画面真实显示单工具完成后进入第2轮等待模型（也实际目击了此前只自动覆盖的WaitingModel真实TTY阶段；未截到1/1瞬时中间态）。
- `completion-and-f2-empty.png`：完成后屏幕既有typed结果块 `[OK] 子任务结果 · hookcheck · 完成 · 14s · 8176 tok` + 子代总结正文（含HOOK_PROGRESS_OK）；F2 `没有正在运行的任务`，ActivityBar消失，父autoWake解释；/exit正常回退出、窗口关闭；进程0。

## 边界
- 真机为真实单工具子代理的 hook 驱动 progress 复验，额外真实截到 WaitingModel第2轮；ExecutingTool阶段本轮在F2打开时已过未截，前批Round47有真实截图但那次生产代码是旧手工单工具路径。多工具逐工具0/2→1/2→2/2与并行非递减由本轮自动测试证明，未真机强迫模型一次响应多个工具。
- 无正式人工签认；新production代码仅观测回调/进度簿记，不改工具调度/结果顺序/确认/通知语义，由全量回归+自动测试核对。
