# 真实后台 shell ActivityBar / F2 / 完成清理开发者 CUA 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；本轮 BackgroundShell ActivitySource 工作树（基线 `0a435f6`）。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke11 bgactivity`，NO_COLOR → rich color off ASCII；local `deepseek-flash`；全部 CUA 操作。

## 实际观察

1. CUA 键入请求：`请调用 run_command_background 工具执行命令：powershell -NoProfile -Command "Start-Sleep -Seconds 15"。不要调用其他工具，完成后只回复 started。`
2. 模型真实调用 `run_command_background`，父回复 `started`；rich 底部实际出现青色 **`⚡ 后台任务 1  F2 查看`**（`activitybar-background-active.png` 为随后第二次任务的活跃条）。
3. 第一任务约 15.2 秒后完成，既有通知 `后台命令 job-1933fa76 已完成：退出码 0，耗时 15.2 秒，没有输出。` 出现，autoWake 父模型 `Thought for 0s…` 后最终展示；ActivityBar 自动消失；当时 F2 面板（在完成边界刚按）已显示 `没有正在运行的任务`。
4. 再请模型调用同一工具运行 `Start-Sleep -Seconds 25`（第二次任务，只回复 started）。约 11 秒后观察到活跃条仍在：
   - `activitybar-background-active.png`：`⚡ 后台任务 1  F2 查看`（同时可见已完成的第一次 job 通知）。
   - `f2-background-active.png`：按 **F2** 后标题 `● 活动任务（F2 关闭）`，一行真实后台项 **`powershell -NoProfile -Command "Start-Sl · 运行中 · 13s`**（label 已按 40 ASCII 截断；ActivityBar 仍显示）。
5. 约 25.2 秒后第二任务完成：通知 `后台命令 job-9905a9eb 已完成：退出码 0，耗时 25.2 秒，没有输出。`；**ActivityBar 自动消失**；仍打开的 F2 面板自动更新为 `没有正在运行的任务`（`completed-f2-empty.png`）。
6. 再按 F2 关闭面板；`/exit` 正常退出回 PowerShell、关闭窗口。

## 边界

- 真实只测后台任务单源（未与 Subagent 同时 active 验证 `子代理 N · 后台任务 M` 混合真计数；纯摘要函数已单测）；仅 2 个先后 short-lived job，F2 活跃时只有 1 行；多 active/8行溢出/排序未真机。
- 无 progress observer：仅 `运行中 · elapsed`；BackgroundShell Queued/Finishing 真实状态未映射（异步底座内部阶段未暴露，统一 Running）。
- F2 活跃截图发生于约13s；后台完成通知展示同时包含既有 legacy 行为；未验证取消/关闭退出时 UI 清除。无正式 UI-M/golden/阶段 PASS。
