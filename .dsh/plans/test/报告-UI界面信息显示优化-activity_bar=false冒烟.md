# UI 界面信息显示优化 — `activity_bar=false` 配置边界真实 CUA 冒烟

- **日期**：2026-12-16
- **基线**：v0.13.1；`c4ae5db`（ui 模板/文档），无代码改动
- **依据**：设计 v1.2 §13.5/§13.7、测试 UI-ACT-08 `activity_bar=false` 边界
- **结论**：**`activity_bar=false` 经 `--config` 临时配置真实生效：active 子代理时摘要条隐藏，但 F2 面板仍显示真实活跃行；完成后正常清空。** 非阶段验收。

## 一、实际执行

- 用 PowerShell 读取本地配置 JSON 深拷贝到 `%TEMP%` 临时文件，仅设 `ui.activity_bar=false`；`CLFCode.exe --config <temp>` 在 Windows Terminal 新窗口 `CLFCode UI smoke12 cfg` 启动；应用加载后立即删除 temp（含凭据副本不落仓库/不进日志）。
- 启动日志：`UI display policy resolved: render_mode=rich color=off activity_bar=off verbose=off`。
- CUA 真实请求 local deepseek-flash：`请立刻调用 subagent 工具一次：description 用 "barchk"，prompt 写 "请用 execute_command 运行 Start-Sleep -Seconds 10，然后只回复 done。" 派发后立即只回复 dispatched。`
- 模型真实派发：父回合 `dispatched`；截图 `active-bar-hidden.png` 显示底部**无** `⚡ 子代理 … F2 查看` 行。
- 活跃期间按 **F2**：`active-f2-still-works.png` 显示 `● 活动任务（F2 关闭）` + 真实行 `barchk · 运行中 · 7s`，仍无 ActivityBar → 配置只隐藏摘要条、F2 同源快照可读。
- 约12s/8011 tok 后完成：既有 `↳ 子任务 barchk 完成…` 通知/autoWake 父最终答复正常，无 bar；F2 面板自动变 `没有正在运行的任务`（`completed-f2-empty.png`）。再 F2 关闭、`/exit` 正常、窗口关闭。
- 证据：`testCLFCode/ui_test/results/rich-activity-bar-off-smoke-20261216/`（README + 3 png）。

## 二、验证/边界

- 验证了配置解析→`CLFRepl` `m_activityBarEnabled=false`→View 不绘摘要条，而 Hub/F2 源仍工作。没有代码改动；沿用 `c4ae5db` 全量 ctest **84/84 passed，11.91s**、v0.13.1。
- 未真机：`activity_bar=false` 下 `/tasks`（同一 provider 理论可用）、后台任务在此配置；`render_mode=legacy/plain`、`color=always|never`、`verbose=true` 真机组合；`/exit` 时未完成任务的取消 UI 清除。
- 无正式 UI-M/golden/ACT-08 或阶段 PASS；90 项未整体回填。

## 三、下一步

Progress observer/UI-PRG、plain renderer、完整 DiffCard/详情/其他 facts；或继续配置边界真机验证（legacy/color/verbose）。
