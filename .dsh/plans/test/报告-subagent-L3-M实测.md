# subagent L3/M CUA 实测报告（进行中，2026-12-16）

- 被测：`bin/Debug/CLFCode.exe` v0.11.0，local `deepseek-flash`（不记录 Key）。
- 专用工作区/证据：`testCLFCode/subagent_test/results/cua-M01-20261216/`（workspace README 副本 + 独立 doc/contextHistory，不污染正式历史）。CUA 通过 Windows Terminal 新标签实际输入/截图。

## M01 自动唤醒关闭 + 排队注入 — PASS
步骤（截图）：`01-off.png` 输入 `/subagent off` →「子任务自动唤醒：关」；`02-off-notice.png` 派发只读 README 子任务，回执 `sub-fee1cfe0`，完成后界面只显示
`⤷ 子任务 readme-review 完成（1s · 5582 tok）（结果将在下次输入时提供）`，**未自动开新回合**；`03-followup.png` 输入「刚才的子任务结果是什么？」后模型引用该结果，正确给出 `README.md` 前 5 行与项目名 CLFCode；`04-exit.png` `/exit` 正常退出。
结构化证据（workspace/doc/contextHistory 父 jsonl）：`header=1,event_log=1,subagent_launch=1,subagent_finish=1,turn=2`；finish=completed/task `sub-fee1cfe0`；turn1 是原始用户请求+assistant/tool；turn2 消息=`user:subagent-notice:sub-fee1cfe0`, `user:刚才的子任务结果是什么？`, `assistant`；通知 taskId 唯一出现 1 次、通知正文长度 573；没有自动产生的额外 turn。CUA 初步判定 **PASS**；最终签认待用户。

### M04 退出级联 — PASS

专用证据 `testCLFCode/subagent_test/results/cua-M04-20261216/`。CUA 启动真实 TUI 并派发子任务 `exit-ping`（`sub-f6ad461d`）运行 `ping -n 60 127.0.0.1`。运行期外部记录：`ping`=1，`CLFCode` PID=12076（`01-child-running.png`）。随后输入 `/exit` → 界面「会话已保存。再见 — CLFCode」并回到 PowerShell（`02-after-exit.png`，脚本等待 3024ms 内已返回）。日志：`12:29:14 [Submit] entry, input=/exit` 同秒 `[Turn] interrupted`；无超时挂住。退出后外部 `ping`=0、`CLFCode`=0，无残留。父 jsonl：`subagent_launch=1,subagent_finish=1`；finish `taskId=sub-f6ad461d,status=cancelled,cancelSource=exit,durationMs=12603,textLen=0`。**CUA 初步判定 PASS**（最终用户签认）。

## 其余 M（待逐项实测）
### M03 ESC 语义（D5）— PASS

专用证据 `testCLFCode/subagent_test/results/cua-M03-20261216/`。CUA 启动真实 TUI，提示让父级在同一回合调用 `subagent` 派 `esc-child` 运行 `ping -n 30`，并自行调用 `execute_command(ping -n 30)`。运行期外部 `ping`=2，日志显示 turn-1 同时有 `event_log subagent ok=True` 与 `execute_command ok=False`（父级前台命令运行中）。CUA 在父回合 busy 且子任务运行时按一次 ESC：`01-after-esc.png` 显示「已中断」、父级 execute_command 被用户中断，子任务 `esc-child` 仍后台。ESC 后结构化：父 `turn=1` 有 2 条 event_log（subagent ok=True / execute_command ok=False），无 subagent_finish；外部 `ping`=1（只剩子任务）。约 28s 后子任务自然完成：`02-child-wake-after-esc.png` 显示 `⤷ 子任务 esc-child 完成（30s · 6415 tok）` 并自动唤醒父级合成回答（子已完成、结果可信）；finish `sub-7b4beb9b completed, durationMs=30898, tokens=6415, textLen=165`；自动唤醒 turn-2 消息=`subagent-notice + assistant`。**ESC 没有杀子任务，子任务完成后仍唤醒；D5 PASS（CUA 初步）**。
注：M03 证据截图取得后，清理输入时 Ctrl+A 未清空恢复文本，误提交了含旧 prompt 的新 turn-3（多出 `subagent_launch sub-cad8d10c` 后测试进程被 PowerShell 结束）；该 turn-3 是验收操作失误的清理残留，不属于 M03 判定证据，M03 以 `turn-1/turn-2`、两张截图与 ESC 后即时进程/日志为准。外部无残留 `ping`/`CLFCode`。

### M05 崩溃孤儿 + resume 幂等 — PASS（发现并修复重复提示缺陷）

专用证据 `testCLFCode/subagent_test/results/cua-M05-20261216/`。CUA 启动真实 TUI，派发 `crash-ping`（`sub-f186b9e8`）运行 `ping -n 60`；运行期外部 `ping`=1，CLFCode PID=10264（`01-running.png`）；PowerShell `Stop-Process -Id 10264 -Force` 强杀后 `CLFCode`=0、`ping`=0（`02-after-force-kill.png`）；重启同 workspace，`/resume 1` 首次正确显示：
`⤷ 子任务通知（恢复）：[系统通知] … <task-notification id="sub-f186b9e8" name="crash-ping" status="failed" duration="0ms" tokens="0"> 运行期中断，结果不可信 </task-notification>`
（`03-resume-first.png`）。**首次实测发现缺陷**：再次 `/resume 1` 同一会话仍重复显示同一孤儿提示（`04-resume-second.png`）。根因：reconcile 只按 turn 行 taskId 判交付，deferred 尚未注入时重复 resume 又返回同一通知；修复：Manager 在进程内记录 `m_shownRecovered`，同一 taskId 孤儿/未送达提示只返回一次（不清随 exit 清理；新进程首次 resume 仍会提示）。重建后 CUA 复测：首次 `/resume 1` 只显示一次通知，第二次 `/resume 1` 只显示“已恢复会话”，无重复通知（`05-fixed-resume-1.png`、`05-fixed-resume-2.png`）；`06-fixed-exit.png` 正常退出。**CUA 初步判定 PASS**（最终用户签认）。

- **M11 前置检查（未执行，INCONCLUSIVE/前置缺失）**：本机 local `agent.image_input=false`；批准步骤引用图片 `测试/image/http-415-连接异常.png` 当前工作区不存在（`测试/image` 无该文件）。不能伪造视觉继承 PASS；需用户提供/授权重建该图片 fixture 并开启 `/vision on` 后再实测。
- M06/M10 按批准 §5.1.1 属 B 档“人工主导、CUA 辅助”，截图不能作唯一判据，需验收人现场或录屏确认观感/瞬时交错；M08/M09 属 C 档保留人工/观察，不能由 CUA 单独判定。当前未记 PASS。
### M07 插件 quiesce — PASS

专用证据 `testCLFCode/subagent_test/results/cua-M07-20261216/`。CUA 启动真实 TUI，派发 `quiesce-ping`（`sub-ae74afda`）运行 `ping -n 15 127.0.0.1`。子任务运行中 `01b-unload-busy.png`：输入 `/plugin unload tools.fileops` →「✗ 对话进行中—回合结束后再执行 /plugin unload」（quiesce 拒绝，未卸载）。等待 22s 后 `02-after-finish.png`：子任务 completed（15s · 5998 tok）并自动唤醒父级汇报 ping 全部收到；随后再输入 `/plugin unload tools.fileops` → `03-unload-idle.png`「✓ 已 unload: tools.fileops」，无 DLL 卸载崩溃；`04-exit.png` 正常退出。外部 `ping`=0、`CLFCode`=0。父 jsonl：launch=1/finish=1 completed tokens=5998，turn=2（原回合+自动唤醒汇报）。**CUA 初步判定 PASS**（最终用户签认）。

## 其余 M（待逐项实测）
- **M02 `/subagent` 四形态（部分 PASS，尚缺 kill all CUA）**：为补齐“最近完成”显示，Manager 增 `listRecent()`（终态 onTerminal 保留最近20，含 Completed/Failed/Cancelled、durationMs、tokens）；`/subagent list` 现在分 Running 与「最近完成」两段。CUA 实测（证据 `testCLFCode/subagent_test/results/cua-M02-20261216/`，专用工作区）：
  - `01-dispatched.png`：真实派发子任务 `sub-87692e6b long-ping`，子代理进入长命令；
  - `02-list-running.png`：输入 `/subagent` 显示 `sub-87692e6b · long-ping · Running · depth 1 · 10s`；
  - `03-kill.png`：输入 `/subagent kill sub-87692e6b` →「已请求取消 sub-87692e6b」；log 命令提交 12:26:54 同秒 `[Turn] interrupted`，finish durationMs=33882（从 12:26:21 起算）→ kill 生效 <1s；外部 `Get-Process ping`=0、`CLFCode`=0；
  - `04-list-recent.png`：再 `/subagent` 显示 `✓ sub-87692e6b · long-ping · Cancelled · 33882ms · 0 tok`，列表字段与落盘一致；
  - `05-exit.png`：`/exit` 正常退出。
  - 结构化：父 jsonl `header=1,event_log=1,subagent_launch=1,subagent_finish=1,turn=1`；finish `taskId=sub-87692e6b,status=cancelled,cancelSource=kill,durationMs=33882,tokens=0,textLen=0`。CUA 输入粘贴后首次 Enter 曾未提交（需点击输入区后 Enter），属终端输入焦点非产品缺陷；未形成子任务进程残留。`off/on` 已在前次 CUA 与 M01 实测；`kill all` 仍仅 qa_CLFSubagentCommands 单测覆盖（空表安全），**尚未做运行中批量取消的 CUA+进程表实机证据，M02 不整体宣称 PASS**。
- M03 ESC / M04 退出级联长命令 / M05 强杀孤儿+resume幂等 / M06 观感（含 busy Enter 提示） / M07 插件 quiesce / M08 摘要期中断 / M09 写冲突观察 / M10 流式交错 / M11 视觉继承：**尚未逐项完成，未回填 PASS**。
### M02 补充：运行中 `/subagent kill all` — PASS（最终 M02=PASS）
专用证据 `testCLFCode/subagent_test/results/cua-M02b-20261216/`。CUA 输入提示派两个并行长命令子代理，真实模型 `subagent` 两次：`sub-f2665df3 long-a`、`sub-f4af3609 long-b`，运行期外部 `Get-Process ping`=2（`01-two-running.png`）。随后输入 `/subagent kill all` → 界面「已请求取消 2 个子任务」（`02c-kill-all-success.png`），再做 `/exit` 正常退出（`03-exit.png`）。退出后结构化证据：父 jsonl `subagent_launch=2, subagent_finish=2`，两条 finish 均 `status=cancelled, cancelSource=kill, durationMs=35135`；外部 `ping`=0、`CLFCode`=0。结合 M01/M02 的 off/on、Running 列表、kill id 与最近完成显示，**M02 四形态整体 PASS**（CUA 输入时 pressKey Enter 偶尔未提交，改用点击输入区 + typeText('\n') 可提交，属验收输入适配不是产品问题）。

- 结论：L3/M 目前 **M01 PASS、M02 PASS、M03 PASS、M04 PASS、M05 PASS、M07 PASS**；M06、M08–M11 未全部完成，不能宣称最终验收或签认。
