# 真实取消子代理 → 类型化 Cancelled 通知（color-on），Round50 smoke28

- **性质**：开发者 CUA 冒烟，非正式 UI-M。
- **构建**：Windows Debug v0.13.1 `7b16113`（Round49 Muted正文修复后二进制），无新代码。
- **环境**：本地配置临时副本仅 `ui.color="always"`；脚本移除NO_COLOR后 `--config temp`；日志 `render_mode=rich color=on activity_bar=on verbose=off`；temp config/script即删。local deepseek-flash；Windows Terminal `CLFCode UI smoke28 canceltyped`。

## 实际过程/观察
1. 用户请求父代理调用 subagent `cancelcheck`，子代真实 `execute_command powershell Start-Sleep -Seconds 45; Write-Output NEVER_EXPECTED`；父答复 waiting；ActivityBar 显示 `⚡ 子代理 1`。
2. 等待期间输入并提交 `/subagent list`：rich命令段实际显示 `▶ sub-d7259e4a · cancelcheck · Running · depth 1 · 17s`（拿到权威taskId）。
3. `/subagent kill sub-d7259e4a` 提交：命令响应 `已请求取消 sub-d7259e4a`；随即屏幕出现**独立类型化取消结果块**（`cancelled-typed-notice-color-on.png`）：
   - 标题实际显示 `⏹ 子任务结果 · cancelcheck · 已取消 · 29s`（状态图标由终端显示为小方块状符号；警告色黄/金色文字，Success绿不同）
   - 下方一行 `已取消(kill)` 为灰色 Muted；
   - 活动条消失；没有 legacy `⤷ 子任务 … 已取消` 重复行；没有父模型自动新答复（取消不触发旧 wake），但通知仍被 UI Custom 泵 drain 显示——证明 Round48 所加 `hasPendingSubagentNotices` 路径真实生效。
4. `/exit` 正常保存退出回 PowerShell；窗口关闭；temp已删。子任务被取消，`NEVER_EXPECTED` 未作为完成结果出现。

## 边界
- 真机验证 Cancelled 的工厂/队列/泵/新建块/颜色显示（Warning黄）。Failed 仍仅自动测试；⏹图标具体终端字形/emoji宽度未做跨终端验证；NO_COLOR的 `[STOP]` Cancelled真机未截，但纯 Renderer 测试覆盖。
- `/subagent list`命令输出为legacy emitContent命令捕获路径，与本轮 typed通知无关，仅用于取taskId；出现输入后第一次Enter未提交、第二次才成功的终端输入现象，不是代码问题证据。
- 非正式阶段 PASS。
