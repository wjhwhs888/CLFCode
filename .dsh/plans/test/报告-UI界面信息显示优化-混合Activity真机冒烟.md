# UI 界面信息显示优化 — 混合 Subagent + Background 活跃计数/F2 递减真实 CUA 冒烟

- **日期**：2026-12-16
- **基线**：v0.13.1；`93c4ada`，无代码改动
- **依据**：设计 v1.2 §13.5 active-only 分桶/终态移除；测试 UI-ACT-07（投影两 active 子代理+后台/随完成递减/全空隐藏）的真机子集
- **结论**：**两个真实只读源同时 active 时 ActivityBar 分桶计数正确显示 `子代理 1 · 后台任务 1`；F2 同时列两行 Running 按启动时间升序；子代理先完成后计数/行数减为仅后台；后台完成后全空隐藏。** 非阶段验收。

## 一、实际执行（开发者 CUA smoke14）

终端 Windows Terminal 新窗口 `CLFCode UI smoke14 mixed`，NO_COLOR→rich color off，local deepseek-flash，默认配置：
1. 请求模型调用 `run_command_background` → `powershell -NoProfile -Command "Start-Sleep -Seconds 40"`；真实后台 job 启动，bar `⚡ 后台任务 1  F2 查看`。
2. 后台仍活跃时请求 `subagent`：description `mixsub`，prompt `用 execute_command Start-Sleep -Seconds 10 后回复 done`；父回合 `dispatched`。
3. `mixed-bar-subagent1-background1.png`：底部真实青色 **`⚡ 子代理 1 · 后台任务 1  F2 查看`**。
4. `f2-mixed-two-rows.png`：按 F2 → `● 活动任务（F2 关闭）` 下两行：
   - `powershell -NoProfile -Command "Start-Sl · 运行中 · 21s`（后台，先启动）
   - `mixsub · 运行中 · 8s`（子代理，后启动）
   证明混合聚合与 startedAt 升序/两源各有真实 active。
5. `after-subagent-background-remains.png`：子代理实际完成（通知 `↳ 子任务 mixsub 完成（12s · 8133 tok）`、autoWake 父答复正常）→ ActivityBar 真实变 `⚡ 后台任务 1  F2 查看`；F2 只余后台行 `… · 运行中 · 26s`。分桶随完成准确递减，没有把子代理历史/完成通知继续计 active。
6. `all-complete-f2-empty.png`：后台 job 约40s 完成（既有 `后台命令 job-… 已完成…` 通知出现）→bar 消失；F2 面板自动变 `没有正在运行的任务`。再按 F2 关闭、`/exit` 正常退出、窗口关闭。
- 证据：`testCLFCode/ui_test/results/rich-mixed-activity-smoke-20261216/`（README + 4 png）。

## 二、边界/未做

- 真机仅一次交叠：1 子代理 + 1 后台、两行同时 Running，先后完成；未真机多子代理/多后台、2+ active 跨状态排序、8行溢出、>50、取消/退出 UI 即时清除、`activity_bar=false` 混合（F2/条隐藏逻辑前已分别证）。
- 无 progress observer：只有 Running+elapsed；无 phase/currentStep/iteration/steps/tokens/lastActivity 真数据；无 typed notice tap/新通知语义，完成通知/autoWake仍既有路径。截图终端宽度导致长行截断（后台label），属显示宽度约束非丢任务。
- 无代码改动；沿用 `93c4ada` 全量 ctest **84/84 passed，15.76s**、v0.13.1。无正式 UI-M/golden/ACT-07 整条/阶段 PASS；90项未整体回填。

## 三、下一步

Progress observer/UI-PRG、plain renderer、完整 DiffCard/详情、其他 facts。
