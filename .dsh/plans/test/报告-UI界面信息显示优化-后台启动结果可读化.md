# UI 界面信息显示优化 — run_command_background 启动事实与可读结果详情

- **日期**：2026-12-25；基线 `42541a0`（v0.13.1）；本轮代码 `e0f08db`。
- **依据**：设计 v1.2 §13.1 原则——工具事实归后端、Projector 只消费结构化事实不解析 raw JSON。接 smoke59 记录缺口：run_command_background 的 Ctrl+O 跟随其后仍是 handler summary raw JSON；默认标题也无 taskId 可操作信息。
- **范围**：CLFToolFacts 追加字段 + ToolExecutor 成功后端解析 + Projector 标题/详情 + 测试；不改后台 Manager/通知/运行语义、模型可见结果、safeInput 已有规则。

## 实现

- `CLFTypes/CLFToolFacts.hpp`（末尾追加）：`bool m_bgLaunchKnown=false; std::string m_bgTaskId; std::string m_bgContent;` 仅 `run_command_background` 成功启动用。
- `CLFCore/CLFToolExecutor.cpp` 新增 `enrichBackgroundLaunchFacts`：仅 `m_outcome==Success` 且 handler JSON object `success==true` 且 `taskId` 非空 string 时 `m_bgLaunchKnown=true/m_bgTaskId=taskId`，若有 string content 复制到 m_bgContent；非JSON/缺字段/失败保持未知不造。finalize 在 `call.m_name=="run_command_background" && toolOk` 时调用（模型可见 result JSON 未改）。
- `CLFView/CLFUiProjector.cpp`：
  - 成功且 `m_bgLaunchKnown` 且 taskId 非空 → 结果行追加 ` · 已启动 <taskId>`（字面来自后端事实，`sanitizeUntrusted`），旧事件保持原标题。
  - 详情分支（在 web/read 之后）用结构化事实生成 `已启动后台任务 <taskId>\n<净化 m_bgContent>`，`detailFromFacts=true`，因此 Ctrl+O/verbose 不再落到 handler summary raw JSON；若内容空仅 taskId 行。仍受 copyText 净化/Store 256KiB 预算。
- 保持上轮 `输入: command` / `cwd` 安全输入段；默认 compact 仍不显示它们。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **23 tests / 386 asserts PASS**（22/376 → +1/+10）：成功启动 JSON→m_bgLaunchKnown/m_bgTaskId/m_bgContent，模型 result 逐字相等；失败 JSON→不造三字段 |
| `qa_CLFUiProjector` | **20 tests / 563 asserts PASS**（19/555 → +1/+8）：标题含 ` · 已启动 job-test-1`；copyText 以 `已启动后台任务 job-test-1` 开头并含可读内容、不含 `"success":true`；无事实旧回退保持原标题/summary |
| `qa_CLFViewRenderer` | 22/507 PASS（未改） |
| `qa_CLFViewStore` | 13/251 PASS（未改） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，13.42s**，exit 0；`--version` v0.13.1 |

## 真实 color-on smoke60（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-bg-result-readable-smoke-20261225/` README + 2 PNG。
- 自建 WT 新窗口；首次 paste 遇 `USER_ACTIVE` 未派发→关闭自建空窗口、等待后重试成功；仅该进程移除 NO_COLOR、local deepseek-flash 默认配置。真实单次 `run_command_background` command `cmd /c echo BG_AUDIT_OK` cwd `src` → job-d6b94b1a 快速完成+autoWake（两次BG_SMOKE_DONE是真实两回合）。
- 默认实际：`⚙ run_command_background cmd /c echo BG_AUDIT_OK` → 绿 `✓ run_command_background cmd /c echo BG_AUDIT_OK · 已启动 job-d6b94b1a`（真实 taskId 可操作）。
- Ctrl+O 实际：上轮已有的 `输入: cmd /c echo BG_AUDIT_OK` / `cwd: src` + 新 `已启动后台任务 job-d6b94b1a` + `started background command job-d6b94b1a (cmd /c echo BG_AUDIT_OK)`；终端可访问文本无 `"success":true`（raw JSON 已被结构化事实替代）。
- `/exit` 正常回 PowerShell；自建窗口关闭；CLFCode 进程0；无 scratch。

## 边界 / 未完成

- 真机仅 color-on、一次成功快速后台任务、成功 JSON；失败 JSON/缺字段/旧事件只自动或未新真机；长任务/取消/完成通知视觉未改。
- autoWake 后模型两次 BG_SMOKE_DONE 的现象是既有行为，本轮未处理；后台任务结果后续通知仍既有。整体目标 active，不标阶段 PASS。
