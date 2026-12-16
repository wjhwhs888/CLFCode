# UI 界面信息显示优化 — V1-B 工具事实字段与 typed outcome 投影验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `3d2a8d5`（V0/V1-A/V1-B ViewText/Projector 第一阶段已入库）
- **依据**：设计 v1.2 §13.1（工具结果/元数据）、§13.3/§13.4；测试 v1.0 UI-VIEW-16（六态符号/状态）与 VIEW-07/08 的 outcome 核心层
- **状态**：**核心工具事实类型、ToolExecutor 核心 outcome/failureKind/duration/exitCode 与 typed outcome 投影已实现并通过自动化；非 V1 阶段验收，界面输出未变。** 工具专属统计/Diff/typed warnings/TurnError 未完成，不写成 PASS。

## 一、实现

### 1. `src/CLFTypes/CLFToolFacts.hpp`（新，纯领域事实）
- `CLFToolOutcome {Success, Failure, Cancelled, Uncertain, DispatchedUnverified, Partial}`；
  `CLFToolFailureKind {None, ProcessExit, ToolError, Timeout, Cancelled, PermissionDenied, Validation, SpawnFailed, Unknown}`；
  `CLFNoticeClass {None, TransientStatus, FinalError, HistoryNotice}`。
- `CLFToolWarning {m_code, m_text, m_needsConfirm}`；`CLFToolInvocationMeta {m_safeName, m_safeTarget, m_redacted, m_detailAllowed, m_safeInput}`；`CLFToolOutcomeMeta {m_outcome, m_failureKind, m_cuaStatus, optional m_processExitCode, m_durationMs, m_factsComplete, m_blocked, m_notExecuted, m_errorCode, m_reason, m_warnings, m_operation, m_path}`。只追加字段；默认值=事实缺失/旧行为。
- `CLFEvents.hpp` 的 `CLFAgentEvent` 末尾追加 `std::optional<CLFToolInvocationMeta> m_toolInvocation`、`std::optional<CLFToolOutcomeMeta> m_toolOutcome`、`CLFNoticeClass m_noticeClass=None`（未改已有字段/枚举值）。

### 2. `CLFView/CLFViewToolOutcome.hpp`（新，纯显示映射）
- 六态 → `CLFViewBlockStatus`：Success→Ok、Failure→Failed、Cancelled→Cancelled、Uncertain→Uncertain、DispatchedUnverified→DispatchedUnverified、Partial→Partial。
- 符号：`✓ / ✗ / ⏹ / ? / ↗ / ◐`；ASCII 无色兜底：`[OK] / [FAIL] / [STOP] / ? / [sent-unverified] / [partial]`。绝不把 DispatchedUnverified/Partial 合并为 uncertain 或显示 ✓。
- `CLFViewTypes.hpp` 的 `CLFViewBlockStatus` 末尾追加 `DispatchedUnverified`、`Partial`；`CLFViewStore` 将两者视为终态（迟到更新冻结，已由测试验证）。

### 3. `CLFUiProjector` 消费 typed facts（保留旧事件过渡 fallback）
- `ToolStarted`：优先使用 `m_toolInvocation.m_safeName/m_safeTarget`；无 typed 时回退 `m_name/m_argsPreview`。
- `ToolFinished`：
  - 若带 `m_toolOutcome`：按 `m_outcome` 映射 status/glyph（不再由 `m_ok`/退出码推断）。
  - typed `m_warnings` 非空 → 逐条净化 Warning 行；**无 typed outcome 的旧事件**才回退 `m_warningText`（typed outcome 分支内仅当 warnings 空时兼容 legacy warningText）。
  - typed 非 Success 且 `m_reason` 非空 → Error/Warning 行；**不再用 legacy displayError/summary 做失败诊断**。
  - `m_cuaStatus=="captured"` → 额外 Muted 行「已捕获（不代表动作成功）」（仍为 Success/✓，文案明确不代表动作成功）。
  - 无 `m_toolOutcome` 的旧事件保留第一阶段 fallback 行为（m_ok/errorKind）。
- `m_copyText` 仍为净化后的 `m_summary`；m_safeInput/详情尚未实现。

### 4. `CLFToolExecutor` 填充核心事实 + 白名单成功修复
- `RunOutcome` 追加 `durationMs`：`run()` 在 handler 路径用 `steady_clock` 测实际执行（含 handler 抛出；不含确认/排队）；fallback 恒 -1。
- `emitToolStarted` 填 `m_toolInvocation`（safeName/safeTarget=keyParam；`computer_` 前缀 redacted=true、detailAllowed=false；普通工具 redacted=false、detailAllowed=true）；`emitToolFinished` 填 `m_toolInvocation` 与 `m_toolOutcome`（只追加）。`m_safeInput` 暂空。
- `buildHandlerOutcomeMeta`（ToolExecutor.cpp 内部）：
  - 普通 handler 解析结果 JSON：`success`/`exitCode`/`errorKind`/`timedOut`/`interrupted`；成功→Success/None；非零普通退出→Failure/ProcessExit + 真实退出码；超时→Failure/Timeout；interrupted→Cancelled/Cancelled；其它 handler 失败→Failure/ToolError；异常→Failure/ToolError/`exception`。
  - `m_processExitCode` 仅真实进程结果（Success 含白名单 exit1、Failure/ProcessExit）写入；超时/取消/无进程保持 nullopt，不造“退出 N”。
  - CUA（`classifyComputerUseResult` 状态存在时）：`ok/captured`→Success、`dispatched_unverified`→DispatchedUnverified、`partial`→Partial、`uncertain`→Uncertain、`cancelled`→Cancelled、`error`/未知→Failure/ToolError，并写 `m_cuaStatus`。
  - `m_factsComplete` 一律暂为 **false**（专属统计未填）；`m_reason` 取 `raw.resultText`（失败/取消等），`m_errorCode` 写稳定码如 `permission_denied/tool_not_found/validation_failed/timeout/non_zero_exit/tool_error/exception`。
  - fallback（未执行）：Failure；permission→PermissionDenied+blocked；not_found→Unknown+`tool_not_found`；cua→Validation+`cua_precheck_failed`+blocked；其它预览/校验→Validation；`m_notExecuted=true`、`durationMs=-1`、无退出码、reason=fallback 结果文本。
- **修复 `formatToolResult` 白名单 exit1**：带 `exitCode` 的 JSON 若显式 `success:true`（grep/rg/findstr/diff/fc exit1 正常结果）返回 ok=true，不再仅凭非零退出码判失败；普通非零/无 success 仍为失败。修复后该正常结果事件 `m_ok=true`、meta=Success、processExitCode=1。
- 未填：读/搜索/列表/web/命令统计、stdout/stderr 分离行数、Diff 事实、typed warnings、m_safeInput、operation/path；无新事件类型。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 投影器（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 8 tests / 282 asserts**，exit 0（原 7/170） |
| ToolExecutor（扩写） | `.\bin\Debug\qa_CLFToolExecutor.exe` | **PASS — 15 tests / 129 asserts**，exit 0（原 14/62） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **77/77 passed，11.97s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增断言：
- `qa_CLFUiProjector` 新用例：六种 outcome 的 helper 映射（status/glyph/ASCII 逐项）；六态经 projector→Store 均终态，迟到 Running 更新不能复活/改标题；typed reason/warnings 优先且净化 `\x1B`；legacy displayError/warningText 不再混入；CUA captured→✓+「已捕获（不代表动作成功）」。
- `qa_CLFToolExecutor` 新 `UI-FACTS` 用例（真实 ToolExecutor + 事件总线）：普通成功（Success、无退出码、duration≥0、invocation 元数据 Start/Finish）；exit0→Success/exit 0；白名单 exit1→Success/exit1 且 m_ok=true；非零 exit3→Failure/ProcessExit/exit3/reason；timeout→Failure/Timeout/无退出码；interrupted→Cancelled/Cancelled/无退出码；普通 tool error→Failure/ToolError/tool_error/reason；handler 抛异常→Failure/ToolError/exception/duration≥0；未知工具 fallback→Failure/Unknown/tool_not_found/notExecuted/duration=-1/无退出码。
- 既有全部 77 target 回归通过（含 `qa_CLFEvents`、Store、AgentLoop、插件域等）。

## 三、未做 / 偏差（不宣称）

- **只完成核心 outcome 层**：没有读取 stats/read 范围/行数/大小、search matched counts、list entryCount、web status/title/body、execute stdout/stderr 分离与行数、操作/diff fact、保留 detail(256KiB/块、8MiB/store)；`m_factsComplete` 恒 false，projector 尚无正式 compact 摘要（时长/退出码/行数等未展示），不能用当前结果宣称 UI-VIEW-01..16 通过。
- typed warnings 后端尚未生成（`m_warnings` 为空）；projector 的 typed 分支只在合成测试验证，实际仍靠 `warningText` 兼容输出。
- `CLFNoticeClass` 仅定义/追加字段，AgentLoop 的 `emitTurnError` 未分类填充；projector 仍未投影 TurnError（瞬态/FinalError 由重试驱动的部分未端到端）。
- CUA outcome 分类代码已写，但本批未用真 Manager 夹具验证；projector 的 captured 只验证合成 meta；CUA 详情禁显/`m_safeInput` 仍待补。
- `formatToolResult` 白名单修复改变 legacy `m_ok` 判定（按批准设计应为正常结果）；既有 77 项全过，未观察到回归，但未新做旧版实机视觉对比。
- 未接 Repl/renderer，**界面输出无变化**；90 项正式测试未整体回填 PASS；无人工 M 项。

## 四、下一步

1. 工具专属事实：从各 handler 结果 JSON 提取/补后端统计（read/search/list/web/command stdout/stderr+行数、write diff fact、invocation safeInput、typed warnings），保持 CUA 脱敏。
2. Projector 正式 compact 摘要/失败诊断/耗时退出码/统计显示 + DiffCard 24-12-6-60；TurnError `CLFNoticeClass` 分类接入瞬态槽。
3. V1-C Renderer：Store+projector 接 Repl，rich/plain、Ctrl+O/verbose、CLI 生效、golden/宽度/净化回归。
