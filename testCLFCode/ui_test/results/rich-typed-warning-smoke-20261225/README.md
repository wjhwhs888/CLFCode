# typed warnings 真实 color-on smoke58（2026-12-25）

- **基线**：`47a1dd6`（v0.13.1）；本轮代码 `04f7ee4`。VS18 Debug 构建 exit0。
- **启动**：CUA `term.launch()` 新建自建 Windows Terminal 窗口；仅该进程移除 NO_COLOR；local deepseek-flash 默认配置；未触碰原隐藏窗口/用户截图。第一次 CUA paste 遇 `USER_ACTIVE`（未派发），关闭自建空窗口、等待桌面静置后重试成功。
- **真实数据**：单行 prompt 让模型只调用一次 `execute_command`，command 原样 `Write-Output 'rm -rf'; Write-Output WARN_AFTER_OK`。出现真实确认条（⚠高风险操作、本次允许/确认本会话此类不再询问/拒绝）；Enter 选「本次允许」后执行。该命令因环境无 Write-Output 可执行程序而失败（✗，59ms），但 stdout 仍打印了 WARN_AFTER_OK；随后重试无害命令 `cmd /c echo rm -rf`，再次出现确认条，Enter 允许后 **成功退出 0，70ms，1 行**，输出 `rm -rf`，模型回复 `WARN_SMOKE_OK`。
- `confirm-high-risk-dialog.png`：第一次真实确认条（含高风险说明、原样参数、本次允许默认选中）。
- `warning-after-failed-command.png`：失败命令块后仍显示 `  ⚠ 命中危险命令模式，需确认`（测试副作用未消失）。
- `success-typed-warning-retained.png`：**成功路径**真实显示
  ```
  ⚙ execute_command cmd /c echo rm -rf
  ✓ execute_command cmd /c echo rm -rf · 退出 0 · 70ms · 1 行
    ⚠ 命中危险命令模式，需确认
    rm -rf
  WARN_SMOKE_OK
  ```
  危险警告由 ToolFinished.m_toolOutcome.m_warnings 经 rich Projector 渲染，成功块后仍在且只显示一份；绿色成功结果不再把警告吞掉；无旧 legacy 重复。
- `/exit` 正常返回 PowerShell；自建窗口关闭；CLFCode 进程 0；无 scratch 文件残留。

## 自动验证

- `qa_CLFToolExecutor` **22 tests / 372 asserts PASS**（21/360 → +1/+12）：真实 execute_command `rm -rf /` 经 prepare 产生 typed warning `dangerous_command`、`needsConfirm=true`、文本含危险命令，并且 `m_warningText` 也保留（调度器成功路径 warningText 转发）；web_fetch POST 得 `web_post_side_effect` 且 `m_warningText` 含 POST。
- 全量：首跑84/85唯一失败为无关 `qa_CLFCuaClient`（非本轮代码；隔离复跑 PASS、再次全量 **85/85 passed 13.13s** exit0）；`--version` v0.13.1。此前同一轮构建全量曾85/85 27.83s含该失败；最终以复跑为准并保留观察记录。
- 现有 qa_CLFUiProjector 已有 synthetic typed warnings（优先于 legacy、不重复）继续通过。

## 边界

- 真机只证危险命令警告在失败→成功路径可见且成功路径仅一份；POST 警告只自动测试，未真机（需真实 POST/确认）。确认条文本来自既有 UI，不是本轮新增。
- typed warnings只覆盖当前两种 prepare 警告（dangerous command/POST）；其它安全提示仍为 legacy fallback；全局60/多文件、plain、详情复制锚定仍未做。非阶段 PASS，整体 active。
