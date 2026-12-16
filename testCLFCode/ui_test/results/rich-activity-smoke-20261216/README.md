# ActivityBar / F2 真实 subagent rich UI 开发者 CUA 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug，`bin/Debug/CLFCode.exe` v0.13.1；本轮 ActivityBar/F2/Hub 接线工作树（基线 `cc42b51`）。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke8 activity`，pwsh 启动；NO_COLOR 非空 → rich color off ASCII `[OK]`；local `deepseek-flash`。
- **操作**：全部经 CUA 窗口级 pressKey/click/typeText，无脚本注入内部状态。

## 截图顺序与实际观察

1. `f2-empty.png`：启动后直接按 **F2**，rich 底部出现面板标题 `● 活动任务（F2 关闭）` 与灰字 `没有正在运行的任务`；无 active 时无 ActivityBar 行。
2. 再按 F2 关闭。CUA 键入：`请立刻调用 subagent 工具一次：description 用 "activitycheck"，prompt 写 "请用 execute_command 运行 Start-Sleep -Seconds 8，然后只回复 done。" 派发后立即只回复 dispatched，不要自己执行其他工具。`
3. `activitybar-active.png`：模型真实派发 `subagent` 后，rich 底部出现青色活动条 **`⚡ 子代理 1  F2 查看`**（在状态点之上、输入区之上）；工具结果异步返回，父回合 `dispatched` 完成但活动条仍在。
4. `f2-active-item.png`：活跃期间按 **F2**，活动条仍显示，面板出现标题 `● 活动任务（F2 关闭）` 与一行 **`activitycheck · 运行中 · 6s`**（真实 active 项，kind=Subagent/name/elapsed）。
5. `f2-completed-empty.png`：等待子代理实际完成后（约 10s，7911 tok），transcript 出现既有完成通知 `↳ 子任务 activitycheck 完成（…）` 并自动唤醒父模型给出最终答复；**ActivityBar 自动消失**；F2 仍处于打开态，面板自动更新为 `没有正在运行的任务`。
6. 再按 F2 关闭面板，然后 `/exit` 正常退出回 PowerShell、关闭窗口。

## 结论/边界

- 端到端验证：真实 SubagentManager launch 发布 → 外部 notifier 置 Hub dirty/PostEvent → UI 主线程 pump → ActivityBar 计数/ F2 面板行显示；完成终态移除→bar 隐藏/F2 空态；既有完成通知与 autoWake 父模型答复仍工作。
- 仅 1 个真实子代理、短暂 active；未验证 2+ active/50项/8行溢出/多 source、取消时 UI 清除、activity_bar=false、plain、`/tasks`、Ctrl+O 与 F2 同开、确认/F12 同按、真实 bg shell；未验证 F2 活跃时输入保持等人工 UX 细项。
- ActivityBar 只接 Subagent source；BackgroundShell 未接 ActivitySource。Progress observer 未接（行无 phase/步数/tokens/live 进度，仅状态+耗时）；无通知 tap/noticeId（完成通知仍走既有 legacy 路径）。
- 无正式 UI-M/golden/ACT-08 整条/阶段 PASS。
