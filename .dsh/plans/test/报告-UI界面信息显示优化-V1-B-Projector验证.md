# UI 界面信息显示优化 — V1-B 投影第一阶段（CLFUiProjector）验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `4b498f8`（V0/V1-A/V1-B ViewText 已入库；本批尚未接 Repl/renderer）
- **依据**：设计 v1.2 §2.1/§13.3/§13.4；测试 v1.0 §2.3 UI-ID/TR 的投影接缝（分区，不是整条正式 PASS）
- **状态**：**投影第一阶段（对话生命周期 + 工具卡过渡投影）已实现并通过新增自动化；非 V1 阶段验收，界面输出未变。** 未执行项不写成 PASS。

## 一、实现

### 1. `src/CLFView/CLFUiProjector.hpp/.cpp`（由 V0 骨架升级为第一阶段投影器）
纯 `clf_view`（只依赖 clf_types/clf_view，无 core/TUI/FTXUI/IO；`project(CLFAgentEvent)` 返回 0..N 条 `CLFViewEvent`，递增 view revision，不抛异常）：
- **TurnStarted**：设置当前回合并清空流式/工具目标状态；`m_text` 非空 → 一个 `user:<turnId>` 的 User 终态块（内容/分行经 `CLFViewText::sanitizeUntrusted`；空文本不造块）。
- **ContentDelta**：同一 `assistant:<turnId>` 流式预览 → 一条 `AssistantDelta`（`m_text` 为 raw delta 片段，由 Store 跨片累积后统一净化，避免拆散 UTF-8/ESC）；终态后迟到 delta 忽略；空文本/缺 turnId 忽略。
- **TurnFinished**：无终态时标记 finalized；用 `m_text` 全文（缺席则已累积 delta）生成一个 `assistant:<turnId>` 的 BlockClosed / Ok 块（净化、按 LF 分行、copyText 为完整纯文本），替换而非追加流式块；空 final 不建空块；重复/冲突 final 与终态后事件不产出事件（幂等依赖 Store 同键终态冻结）。
- **Interrupted**：把未定稿 assistant 流式块收敛为 `Interrupted`（含已有部分文本，空内容带部分文本仍可见）；`inputCommitted=false` 且无内容（摘要期/预取消）不建块；之后的事件忽略。
- **TurnFailed**：未定稿 assistant（如有部分文本）收敛为 `Failed`，再发一个 `FinalError` 事件（`error:<turnId>`、Error/Failed、标题 `✗ <首行截断>`、错误文本净化成分行 Error tone）；重复失败/迟到事件忽略。无部分输出时只有一个 FinalError 块。
- **ToolStarted**：需 `ev.m_turnId` + `ev.m_callId`；生成 `tool:<callId>` / Running / ToolInvocation 块，标题 `⋯ <name> <已净化 argsPreview>`，记住该 call 的安全目标。
- **ToolFinished**：同一 `tool:<callId>` BlockClosed；`m_ok` → Ok/`✓`，`m_errorKind=="interrupted"` → Cancelled/`⏹`，其余失败 → Failed/`✗`；标题复用 Started 记住的安全目标（无 Started 则仅 name）；`m_warningText` → Warning 行；失败诊断**过渡 fallback**：legacy `m_displayError`（空则 `m_summary`）经净化 → Error 行；`m_copyText` 为净化后的 `m_summary`。缺 turnId/callId 忽略。
- **明确未投影**：ReasoningDelta、StatusChanged、TodoUpdated、DiffPreview、TurnError（缺类型化分类，不按文案猜）、History*/通知类。`TurnStarted.m_notices/m_jobNotices` 暂未投影。
- `reset()`：清 revision/当前回合/流式累积/工具目标/终态标记。

### 2. 后端工具事件补 turnId（只追加字段，不改业务语义）
- `CLFToolExecutor` 构造尾参新增 `std::string currentTurnId = {}`（默认空=旧调用兼容），成员 `m_currentTurnId`。
- `emitToolStarted`/`emitToolFinished`/`emitDiffPreview` 填 `ev.m_turnId = m_currentTurnId`；`CLFAgentLoop::executeToolCalls` 构造 executor 时传 `m_currentTurnId`。此前工具事件缺 turnId，无法满足冻结契约的 `(turnId,callId)` 块身份。
- `qa_CLFToolExecutor` A1 用例补断言：Start/Finish 事件 `m_turnId=="turn-ui-qa"`（原 14 tests 回归仍全过；现 **14 tests / 62 asserts**）。

### 3. `CLFViewStore` 流式净化补强
- Store 新增私有 raw assistant 累积表：`AssistantDelta` 的 raw 片段先累积，再把**整段**经 `CLFViewText::sanitizeUntrusted` 后写 `m_copyText/m_lines`；跨 delta 的 UTF-8 码点/ESC 序列不误伤；对外字段始终无原始控制字节。final 终态替换时清 raw；`reset()` 清 raw。
- `qa_CLFViewStore` 新增 `UI-ID-07b`（拆半 UTF-8 中间态→合流恢复；ESC 与 `[31m` 跨片→`\x1B[31m`；NUL→`\x00`；final 替换）；现 **11 tests / 172 asserts** 全过（原 10/152）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0；`CLFUiProjector.cpp`、3 个相关 qa、`CLFCode.exe` 生成 |
| 新投影测试 | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 7 tests / 170 asserts**，exit 0 |
| Store 回归+新增 | `.\bin\Debug\qa_CLFViewStore.exe` | **PASS — 11 tests / 172 asserts**，exit 0 |
| ToolExecutor 回归 | `.\bin\Debug\qa_CLFToolExecutor.exe` | **PASS — 14 tests / 62 asserts**，exit 0（含新 turnId 断言） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **77/77 passed，11.78s**，exit 0（原 76 + 新 1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFUiProjector` 覆盖：TurnStarted User 净化/分行/空文本；多次 delta 同块累积接 Store；final 全文替换、重复/冲突 final、终态后 delta 忽略、无 delta 直接 final、空 final；Interrupted 收敛与 inputCommitted=false；TurnFailed 部分块失败 + 单 FinalError + 净化 + 重复忽略 + 无部分输出单错误；Tool Started/Finished 同卡收敛/标题目标复用/安全净化/失败 Error 行/警告 Warning 行/interrupted→Cancelled；非投影事件/缺身份忽略不推进 revision；reset 清态。

## 三、未做 / 偏差（不宣称）

- **工具投影是过渡态**：尚未消费 `CLFToolOutcomeMeta`/`CLFToolInvocationMeta`/`CLFResultDiffFact`；`m_ok` + `errorKind` 只覆盖 Ok/Failed/Cancelled 三态，没有 Uncertain/DispatchedUnverified/Partial/Timeout/PermissionDenied 等正式 outcome/failureKind 映射；无耗时、退出码、行数/命中数/条目数/HTTP/diff 统计/DiffCard；标题还没有 `✓ <tool> <动作摘要> · 退出 N · 耗时 · 行数` 等正式格式；失败诊断还用 legacy displayError/summary fallback 行。**不能宣称 UI-VIEW-01..16 通过。**
- **TurnError 瞬态/FinalError 分类未接**：缺后端 `CLFNoticeClass` 类型化字段；当前不投影 TurnError（`⚠ retry` 不进状态槽），进度/瞬态状态机仍只由 Store 单测手工事件证明。`TurnFailed` 作为最终失败已投影 FinalError，但重试耗尽与 transient 的去重/合流尚未端到端覆盖。
- **通知/任务**：未类型化 subagent/background notice 投影、无 Activity/PRG/SUB/JOB；未做 `m_notices` 历史通知。
- **未接 Repl/renderer**：没有 rich/plain 渲染、`Ctrl+O`/verbose、DiffCard、detail 上限、活动条；现有界面输出完全未变；UI-ID/TR 的正式整条仍不记 PASS。
- 未做真实 TTY/CUA 人工复核；90 项正式测试表未回填。
- 附加：`qa_CLFViewContract`/`qa_CLFViewText`/`qa_CLFUiPolicy` 此前 V0/V1-B 报告仍有效；本批只更新 Store 计数（11/172）。

## 四、下一步

1. **后端事实字段**（只追加）：`CLFToolOutcomeMeta`/`CLFToolInvocationMeta`/`CLFResultDiffFact`/`CLFNoticeClass` 到 clf_types/事件；ToolExecutor/AgentLoop 填充 outcome/failureKind/duration/exitCode/工具统计/diff 事实（CUA 脱敏 `m_detailAllowed=false`、禁止 raw args/type_text/截图文字进详情）。
2. **投影补全**：工具正式摘要/失败首因/outcome 映射、DiffCard 24-12-6-60、TurnError 瞬态槽、通知注入/幂等、Attachment 白名单。
3. **V1-C Renderer**：`CLFViewStore` + projector 接 Repl；rich/plain 渲染、`Ctrl+O`/`ui.verbose`、`--plain/--no-color` 实际生效；golden/宽度/净化测试；之后人工 M 项。
