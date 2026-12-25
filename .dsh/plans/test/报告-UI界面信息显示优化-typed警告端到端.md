# UI 界面信息显示优化 — typed warnings 端到端（危险命令 / POST 副作用）

- **日期**：2026-12-25；基线 `47a1dd6`（v0.13.1）；本轮代码 `04f7ee4`。
- **依据**：已批准设计 v1.2 §13.1/§13.9（`CLFToolOutcomeMeta.m_warnings` typed code+text+needsConfirm 由后端给出；rich 优先 typed、legacy 仅回退；安全/远端副作用 warning 确认前显示、完成后保留相应 typed 状态）。此前 Projector 已有 m_warnings 消费分支，但 ToolExecutor 从未填充（只设置 legacy warningText）；且调度器成功路径没把 prepare 的 warningText 带到 finalize，成功后警告会消失。
- **范围**：CLFToolExecutor prepare/finalize typed warnings + CLFToolScheduler 警告转发 + 测试。不新增警告种类、不改确认 UI/安全判定/模型可见输出。

## 实现

- `PreparedCall` 追加 `std::vector<CLFTypes::CLFToolWarning> warnings`（prepare stage 产生）。
- `CLFToolExecutor::prepare`：命中危险命令模式时除既有 warningText 外 push `{code:"dangerous_command", text:"⚠ 命中危险命令模式，需确认", needsConfirm:true}`；web_fetch POST 时 push `{code:"web_post_side_effect", text:"⚠ POST 请求有远端副作用，需确认", needsConfirm:true}`。
- `finalize`：成功 handler 路径 `outcomeMeta.m_warnings = pc.warnings`；fallback/denied 路径也把 pc.warnings 填到 fallbackMeta.m_warnings，让确认前已展示的警告在工具块中继续可见。Projector 已有逻辑优先 typed m_warnings（每行 Warning tone），只有 m_warnings 空才用 ev.m_warningText。
- `CLFToolScheduler`：prepare 返回后（非 Aborted）先 `s.warningText = std::move(po.warningText)`，Fallback 不再二次移动；成功 finalize 调用第三个空串参数改为 `s.warningText`。这样 legacy warningText 与 typed warnings 两条路在成功后均保留，且 rich 不双打（typed 优先）。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **22 tests / 372 asserts PASS**（21/360 → +1/+12）：真实危险命令 `rm -rf /` → m_warnings size1 code dangerous_command needsConfirm true 文本含危险命令；finished.m_warningText 也含危险命令；web_fetch POST → code web_post_side_effect needsConfirm true 含POST且 warningText 含POST |
| 其余 UI 相关套件 | qa_CLFUiProjector 19/555、qa_CLFViewRenderer 22/507、qa_CLFViewStore 13/251 PASS（未改） |
| 全量 ctest 首跑 | **84/85**，唯一失败 `qa_CLFCuaClient`（与本轮无关）；隔离复跑 PASS（1.66s） |
| 全量 ctest 复跑 | **85/85 passed，13.13s**，exit 0；`CLFCode.exe --version` v0.13.1 |

- 观察项：本轮全量首跑 `qa_CLFCuaClient` 失败、隔离及复跑均 PASS，根因未定位，属非 UI 间歇，不改测试/不称稳定。此前历史 `qa_CLFAsyncTaskManager` 等间歇未重现。

## 真实 color-on smoke58（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-typed-warning-smoke-20261225/` README + 3 PNG。
- 自建 WT 新窗口、仅该进程 Remove NO_COLOR、local deepseek-flash 默认配置。第一次 CUA paste 遇 `USER_ACTIVE` 未派发 → 关闭自建空窗口、等待后重试成功（未绕过用户输入）。
- 真实 prompt 只调用一次 execute_command：`Write-Output 'rm -rf'; Write-Output WARN_AFTER_OK`（无害打印）。真实确认条出现（高风险工具说明、本次允许/本会话不再询问/拒绝），Enter 选本次允许；该环境无 Write-Output 可执行程序故 ✗ 失败，但失败块后已实际显示 `⚠ 命中危险命令模式，需确认`。
- 再让模型调用无害且成功的 `cmd /c echo rm -rf`（字面含危险模式只打印）：再次真实确认条 → Enter 允许 → **绿色成功** `✓ execute_command cmd /c echo rm -rf · 退出 0 · 70ms · 1 行`，下面实际 `⚠ 命中危险命令模式，需确认`、`rm -rf`，模型回复 WARN_SMOKE_OK。警告在成功块后仍显示、仅一份，未重复 legacy。
- `/exit` 正常返回 PowerShell；自建窗口关闭；CLFCode 进程 0；无 scratch 残留。

## 边界 / 未完成

- 真机只证危险命令 warning 在失败与成功路径保留/不重复；POST warning 只自动测试（无真实 POST 确认）；其它安全提示仍 legacy fallback。
- typed warnings 只补已有两种 prepare 警告，不是所有 warning 类型/确认后 state 全覆盖；全局60/多文件、plain、详情分区/复制/锚定等仍缺。整体目标 active，不标阶段 PASS。
