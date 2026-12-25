# run_command_background 启动事实与可读结果详情真实 color-on smoke60（2026-12-25）

- **基线**：`42541a0`（v0.13.1，safeInput 已入）；本轮代码 `e0f08db`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，13.42s** exit0。
- **启动**：CUA `term.launch()` 自建 Windows Terminal 新窗口；首次 paste 遇 `USER_ACTIVE`（未派发），关闭自建空窗口等待后重试成功；仅该进程移除 NO_COLOR；local deepseek-flash 默认配置。
- **真实数据**：同一单行 prompt 让模型只调用一次 `run_command_background`：command `cmd /c echo BG_AUDIT_OK`、cwd `src`。模型真实调用成功，后台任务 `job-d6b94b1a` 快速完成；autoWake 后出现两次 `BG_SMOKE_DONE`（两回合）。
- `default-title-launched-task-id.png`：默认 compact 实际标题：
  ```
  ⚙ run_command_background cmd /c echo BG_AUDIT_OK
  ✓ run_command_background cmd /c echo BG_AUDIT_OK · 已启动 job-d6b94b1a
  ```
  结果行追加真实 taskId，便于 `/background` 查看/取消；不显示完整命令。
- `ctrl-o-readable-background-result-no-json.png`：Ctrl+O 实际 Muted 内容
  ```
    输入: cmd /c echo BG_AUDIT_OK
          cwd: src
    已启动后台任务 job-d6b94b1a
    started background command job-d6b94b1a (cmd /c echo BG_AUDIT_OK)
  ```
  已启动结构化事实替代了上一轮仍出现的 handler summary JSON；真实终端可访问文本中无 `"success":true`。随后仍可见详细视图的思考行（Ctrl+O 原语义）。
- `/exit` 正常回 PowerShell；关闭自建窗口；CLFCode 进程0；无 scratch。

## 自动验证

- `qa_CLFToolExecutor` **23 tests / 386 asserts PASS**（22/376 → +1/+10）：真实 run_command_background 成功 JSON→`m_bgLaunchKnown=true`、`m_bgTaskId=job-test-1`、`m_bgContent`含 started background command，模型可见 result JSON 逐字未改；失败 JSON→不造三字段。
- `qa_CLFUiProjector` **20 tests / 563 asserts PASS**（19/555 → +1/+8）：known→标题含 ` · 已启动 job-test-1`、copyText以`已启动后台任务 job-test-1`开头含可读内容且无 `"success":true`；缺事实旧回退保持原标题/raw summary。
- `qa_CLFViewRenderer` 22/507 PASS；`qa_CLFViewStore` 13/251 PASS；全量85/85 13.42s；`--version` v0.13.1。

## 边界

- 真机仅 color-on、一次成功的快速后台命令、taskId `job-d6b94b1a`；失败/取消/长任务通知/窄窗/旧事件只自动或未新真机。
- 本轮只把 run_command_background 启动成功的结果详情可读化；后续任务完成通知、状态查询等仍按既有；非阶段 PASS，整体 active。
