# 真实 subagent progress observer — rich F2 真机冒烟（2026-12-16 Round47）

- **性质**：开发者 CUA 冒烟，非正式人工 UI-M/阶段 PASS。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `8eaff91` + 本轮已批准只读 observer 代码。
- **配置/环境**：默认本地配置（日志 `render_mode=rich color=off activity_bar=on verbose=off`），NO_COLOR，local deepseek-flash；Windows Terminal 新窗口 `CLFCode UI smoke24 progress`；CUA。未使用临时配置/未修改配置/未写模型提示 secret。

## 实际观察
1. 请求模型 `subagent` 启动 `progcheck`，子代理自行调用一次 `execute_command` 运行 `powershell ... Start-Sleep -Seconds 18; Write-Output PROGRESS_DONE`。父代理先显示已派发并等待。子代理活跃时按 F2：
   - `progress-executing-tool.png`：ActivityBar `⚡ 子代理 1  F2 查看`；F2标题 `● 活动任务（F2 关闭）`；实际行
     `progcheck · 运行中 · 6s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 5s 前`
   - 这来自真实 CLFAgentLoop→Manager ProgressSink→原子快照→Hub→F2 投影，不是 fake/banner。
2. 等待完成（`progress-complete-f2-empty.png`）：屏幕既有通知 `↳ 子任务 progcheck 完成 (20s · 8175 tok)`，F2 `没有正在运行的任务`；父答复 `done`。活动条已消失；既有完成通知/唤醒未变。
3. 第二次继续请求 `subagent` 启动 `phasecheck`（子代 Sleep10）；F2 活跃时另次截图（未另存重复图）见 `phasecheck · 运行中 · 2s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 1s 前`；最终屏幕通知 `↳ 子任务 phasecheck 完成 (12s · 8215 tok)`，F2仍空。`/exit` 正常保存退出回 PowerShell、窗口已关。
4. 真实只目击/F2截图 `ExecutingTool` phase（第1轮、0/1步、execute_command、最近活动）和终态清除；Starting/WaitingModel/Finalizing、步骤1/1、多工具/取消未在真机截图。tokens运行中不显示；完成通知里的8175/8215tok是既有终态缓存路径。

## 边界
- 当前 progress 只来自真实 subagent AgentLoop 自身检查点；BackgroundShell 仍无 progress。
- 单工具批次才有 currentStep+0/1→1/1；多工具批次只通用 `执行工具`且省略步数，无逐工具开始/完成钩子。
- tokens运行中恒 -1；未新增 Queued/Finishing；未实现 typed completion tap/noticeId（通知仍 legacy emitContent 文本）；无正式阶段验收。
