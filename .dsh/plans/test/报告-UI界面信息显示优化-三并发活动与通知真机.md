# UI 界面信息显示优化 — 3个真实并发subagent的实时progress、F2三行与三条typed通知（Round53）

- **日期**：2026-12-16（Round53）
- **基线**：v0.13.1；起始`8c8fae7`，代码同`7b16113`，本轮仅证据/文档无代码改动。
- **依据**：§13.5/§13.6/§五；补先前“多active>2未真机”“F2多行真实progress/排序仅自动”；V2真实observer与typed tap组合边界。
- **结论**：**临时配置 max_active=4、autoWake off 下，三个真实subagent同时活跃，ActivityBar真实 `子代理3`，F2打开实见三行按start升序（tripleA→B→C），每行都有各自真实observer progress（运行中、elapsed、执行工具 execute_command、第1轮、0/1步、最近活动）；全部完成后三条独立typed `[OK] 子任务结果…完成` 按完成顺序C→A→B出现，正文不串、不重复、无legacy行，F2空/活动条消失，无父自动合成答复。** 非阶段验收。

## 一、真机执行（smoke32）
- `%TEMP%` 配置副本来自本地JSON仅设 `agent.subagent_max_active=4`、`agent.subagent_auto_wake=false`；启动后即删；日志默认rich color off activitybar on verbose off；local deepseek-flash；无新代码。
- 父在任务仍active时依次派真实subagent：tripleA Sleep45→TRIPLE_A_DONE，父wait-A；仍在时派tripleB Sleep30→TRIPLE_B_DONE，父wait-B；仍在时派tripleC Sleep15→TRIPLE_C_DONE，父wait-C。ActivityBar各步由真实快照拉取显示 `子代理1`→`子代理2`→**`子代理3`**。
- **`three-active-f2-progress.png`**：按F2同屏真实三行：
  ```
  ● 活动任务（F2 关闭）
  tripleA · 运行中 · 39s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 39s 前
  tripleB · 运行中 · 22s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 21s 前
  tripleC · 运行中 · 10s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 9s 前
  ```
  三行来自三个真实Task自有ProgressSink不同的progress（不同elapsed/最近活动），按start升序A旧→B→C新；同屏ActivityBar仍子代理3。**不是fake，也不是复制同一行；证明真实observer progress→Manager快照→Hub→F2可由多个active同时驱动。** 三行未到8行上限，无溢出。
- **`three-typed-notices-and-f2-empty.png`**：完成后实际typed顺序：
  1. `[OK] 子任务结果 · tripleC · 完成 · 17s · 8188 tok` +多行正文含TRIPLE_C_DONE
  2. `[OK] 子任务结果 · tripleA · 完成 · 46s · 8089 tok` +多行正文含TRIPLE_A_DONE
  3. `[OK] 子任务结果 · tripleB · 完成 · 32s · 8097 tok` +多行正文含TRIPLE_B_DONE
  F2仍开但显示 `没有正在运行的任务`；底部ActivityBar消失（0 active）；各块tokens/耗时/正文不串、无重复、无legacy `⤷`行。autoWake off因此父仍分别wait-A/wait-B/wait-C，无新父合成答复。`/exit`正常回PowerShell、窗口关闭；temp配置已删。
- 完成顺序C→A→B不是派发顺序；short/interactive调度实际duration含模型与调度，非Sleep数值；只如实记录。

## 二、验证
- 本轮无代码改动；同`7b16113`代码树Round49全量ctest **84/84 passed，11.66s**、build exit0、v0.13.1继续有效；Renderer10/180、Store13/249、SubagentActivity5/123既有自动覆盖。Panel纯测试（10 items max8 rows overflow）早前通过，本轮真机仅3 active未溢出不冒充实测溢出。
- 全部窗口关闭、CLFCode进程0、临时config已删；无凭据入库/打日志。

## 三、边界/未完成
- 真机仅临时max_active4、同时3条Completed、autoWake off、NO_COLOR；未真机4条、8行溢出（真实subagent上限4，多源混合也需更多）、50 cap/压力；未真机三active混Failed/Cancelled、autoWake on三条合成回合顺序、重试/重复终态、resume重放/重连清除。
- F2行最近活动为真实observer lastActivity显示值（A=39s等）未额外解释/修改；无百分比/ETA；多工具批次仍只通用无step（本轮各子代理单工具调用，故见execute_command/0-of-1）。
- V1完整DiffCard阈值/折叠/专用复制/锚定、plain新renderer、其他工具facts、正式90项/人工UI-M/golden仍缺；整体目标未完成，不标阶段PASS。

## 四、下一步
剩7轮按实际补关键边界或做最终诚实交接/清点；不把真实部分完成写成全目标complete。
