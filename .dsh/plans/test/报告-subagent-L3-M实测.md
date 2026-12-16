# subagent L3/M CUA 实测报告（进行中，2026-12-16）

- 被测：`bin/Debug/CLFCode.exe` v0.11.0，local `deepseek-flash`（不记录 Key）。
- 专用工作区/证据：`testCLFCode/subagent_test/results/cua-M01-20261216/`（workspace README 副本 + 独立 doc/contextHistory，不污染正式历史）。CUA 通过 Windows Terminal 新标签实际输入/截图。

## M01 自动唤醒关闭 + 排队注入 — PASS
步骤（截图）：`01-off.png` 输入 `/subagent off` →「子任务自动唤醒：关」；`02-off-notice.png` 派发只读 README 子任务，回执 `sub-fee1cfe0`，完成后界面只显示
`⤷ 子任务 readme-review 完成（1s · 5582 tok）（结果将在下次输入时提供）`，**未自动开新回合**；`03-followup.png` 输入「刚才的子任务结果是什么？」后模型引用该结果，正确给出 `README.md` 前 5 行与项目名 CLFCode；`04-exit.png` `/exit` 正常退出。
结构化证据（workspace/doc/contextHistory 父 jsonl）：`header=1,event_log=1,subagent_launch=1,subagent_finish=1,turn=2`；finish=completed/task `sub-fee1cfe0`；turn1 是原始用户请求+assistant/tool；turn2 消息=`user:subagent-notice:sub-fee1cfe0`, `user:刚才的子任务结果是什么？`, `assistant`；通知 taskId 唯一出现 1 次、通知正文长度 573；没有自动产生的额外 turn。CUA 初步判定 **PASS**；最终签认待用户。

## 其余 M（待逐项实测）
- M02 `/subagent` 四形态：CUA 已测 list/off/on，但按代码检查 `cmdSubagent list` 当前仅列 `listTasks()`（运行中），未保留“最近完成”条目（含耗时/tokens），与 M02 第1步验收口径有差距，待实测确认并修复；kill <id>/all 已由 qa_CLFSubagentCommands 单测覆盖，尚需 CUA + 进程表实机证据。
- M03 ESC / M04 退出级联长命令 / M05 强杀孤儿+resume幂等 / M06 观感（含 busy Enter 提示） / M07 插件 quiesce / M08 摘要期中断 / M09 写冲突观察 / M10 流式交错 / M11 视觉继承：**尚未逐项完成，未回填 PASS**。
- 结论：L3/M 未全部完成，不能宣称最终验收或签认。
