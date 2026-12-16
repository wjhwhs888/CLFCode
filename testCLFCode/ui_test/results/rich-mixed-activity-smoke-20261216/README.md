# 混合 Subagent + Background 活跃计数/F2/递减真实 CUA 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；`93c4ada`，本轮无代码改动。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke14 mixed`，NO_COLOR → rich color off ASCII；local `deepseek-flash`；CUA 操作。默认配置 `activity_bar=on`。

## 截图顺序与实际观察

1. CUA 请求模型调用 `run_command_background` 执行 `powershell -NoProfile -Command "Start-Sleep -Seconds 40"`，只回复 started。模型真实调用后底部出现 `⚡ 后台任务 1  F2 查看`。
2. 后台仍活跃时，CUA 请求 `subagent`：description `mixsub`，prompt 要子代理 `execute_command Start-Sleep -Seconds 10` 后 reply done；父立即 `dispatched`。
3. `mixed-bar-subagent1-background1.png`：底部真实显示青色 **`⚡ 子代理 1 · 后台任务 1  F2 查看`**（两源混合真实分桶）。
4. `f2-mixed-two-rows.png`：按 F2 后标题 `● 活动任务（F2 关闭）`，两行同时 active：
   - `powershell -NoProfile -Command "Start-Sl · 运行中 · 21s`（较早启动的后台 job）
   - `mixsub · 运行中 · 8s`（较晚启动的子代理）
   两行均 Running，按 startedAt 升序显示，ActivityBar 仍在。
5. `after-subagent-background-remains.png`：约12s子代理完成后，既有 `↳ 子任务 mixsub 完成（12s · 8133 tok）` 通知与 autoWake 父答复出现；ActivityBar 真实计数减为 **`⚡ 后台任务 1  F2 查看`**；F2 面板只剩一行后台 job **`… · 运行中 · 26s`**（子代理行已移除）。
6. `all-complete-f2-empty.png`：后台约 40s 也完成后，既有 `后台命令 job-… 已完成…` 通知出现；**ActivityBar 消失**；仍开着的 F2 面板自动变 `没有正在运行的任务`。再 F2 关闭、`/exit` 正常退出回 PowerShell、关闭窗口。

## 边界

- 仅一次真实交叠：1 子代理 + 1 后台任务，两者先后结束；未真机 2+ 子代理、2+ 后台、50项/8行溢出/多排序状态混合、取消/关闭时 UI 清除。
- F2 两行耗时取自渲染时 steady now 与各自 startedAtMs；截图仅证明显示与真实顺序一致；不涵盖 Progress phase/step/tokens/observer。
- `activity_bar=false` 下混合来源隐藏条但仍可 F2 由源码同一判定；未单独真机混合此配置。无正式 UI-M/golden/ACT-08/阶段 PASS。
