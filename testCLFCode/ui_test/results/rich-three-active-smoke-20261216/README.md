# 3 个真实并发 subagent → ActivityBar `子代理 3` / F2 三行实时progress / 三条typed完成通知（Round53 smoke32）

- **性质**：开发者 CUA 冒烟，非正式 UI-M。
- **构建**：v0.13.1 `7b16113` 代码二进制（当前起始HEAD`8c8fae7`，本轮无代码改动）。
- **环境**：临时 `%TEMP%` 配置副本（本地配置副本仅改 `agent.subagent_max_active=4`、`agent.subagent_auto_wake=false`；不含凭据副本入库/打日志；启动后立即删除）。日志 `render_mode=rich color=off activity_bar=on verbose=off`；local deepseek-flash；Windows Terminal smoke32 maxtriple；NO_COLOR。
- **真实任务**：父依次在子代理仍活跃时派发三个真实 `subagent`，每个子代真实调用 execute_command PowerShell Sleep→echo：
  - `tripleA` Sleep45→TRIPLE_A_DONE
  - `tripleB` Sleep30→TRIPLE_B_DONE
  - `tripleC` Sleep15→TRIPLE_C_DONE

## 实际观察
1. 派A后 ActivityBar `⚡ 子代理1 F2查看`，父回wait-A。
2. A仍活跃时派B，父回wait-B，ActivityBar真实 `⚡ 子代理2 F2查看`。
3. A/B仍活跃时派C，父回wait-C，ActivityBar真实 **`⚡ 子代理3 F2查看`**。
4. `three-active-f2-progress.png`：按F2打开活动面板，真实三行（start升序 A→B→C），同时同屏：
   ```
   ● 活动任务（F2 关闭）
   tripleA · 运行中 · 39s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 39s 前
   tripleB · 运行中 · 22s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 21s 前
   tripleC · 运行中 · 10s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 9s 前
   ```
   三真实Task的自有observer progress→Manager快照→Hub→F2，**非fake/非合成**；三行<8未触发溢出。
5. `three-typed-notices-and-f2-empty.png`：等待后三任务全部完成。实际transcript依次出现三个独立typed结果块（按完成顺序）：
   - `[OK] 子任务结果 · tripleC · 完成 · 17s · 8188 tok` +多行正文，含TRIPLE_C_DONE
   - `[OK] 子任务结果 · tripleA · 完成 · 46s · 8089 tok` +正文含TRIPLE_A_DONE
   - `[OK] 子任务结果 · tripleB · 完成 · 32s · 8097 tok` +正文含TRIPLE_B_DONE
   F2底部 `没有正在运行的任务`，ActivityBar消失（0 active）。各块独立正文不串、无重复、无legacy `⤷`行。autoWake已在临时config关闭，父仍wait-A/wait-B/wait-C，无新增合成父答复。`/exit`正常保存退出回PowerShell、窗口关闭；temp config已删。
- 观察：完成顺序C→A→B（非派发顺序）；duration为登记→终态真实值，含模型/调度开销，不由Sleep值猜测。F2最近活动 ages 来自真实progress lastActivity，A=39s可能是其最近一次事件在早期（真实显示如此，不修改数字）。

## 边界
- 本轮仅真实3 active（temp `subagent_max_active=4`；默认配置2）/Completed/autoWake off/NO_COLOR。>3（上限4）、8行溢出（需>8 provably capped? actual active上限4 so 8 rows needs mixed sources）、50 cap、混Failed/Cancelled三并发、autoWake on三条合成顺序、重试重复、resume重放、tap压力仍未真机。纯Panel单测有10项/8行溢出，不冒充实机。
- 真实duration不等同Sleep；provider并发行为未内部取证。颜色/tone无新真机（本轮NO_COLOR）。
- 无代码改动；沿用Round49同代码树全量ctest84/84 11.66s、v0.13.1。非阶段PASS。
