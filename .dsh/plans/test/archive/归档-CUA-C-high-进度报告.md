# CUA C-high 阶段进度与验收报告（用户已签收 PASS）

- 状态：**已完成，用户于 2026-12-15 明确签收 PASS**；本文件记录已完成接线、自动化证据、真实 LIVE/人工 smoke 证据及非阻塞边界。
- 分支：`feat/cua-low`；未推送远端。
- 当前 HEAD：签收提交见 `git log -1`（签收前代码 HEAD `97af44e`）。
- 前置：C-low 自动化门禁已通过，正式证据见 `.dsh/CUA-C-low-验证报告.md`（提交 `3ff6365`）。

## 0. 验收签收

- 用户于 2026-12-15 审阅 C-low/C-high 自动化、真实 API LIVE、真实终端人工 smoke 与报告后，明确回复 **“OK，签收”**。
- 签收范围：CUA C-low 独立底层 + C-high Manager/ClientBackend/工具/配置/Executor/AgentLoop/main/TUI/Attempt/F12/结果语义接线，以及 `.dsh/CUA-LIVE-验证报告.md` 中真实 API、真实模型、真实窗口和人工 FTXUI/F12 证据。
- 证据包：`.dsh/CUA-C-low-验证报告.md`、`.dsh/CUA-LIVE-验证报告.md`、本报告、`.dsh/PROGRESS.md`，人工实机截图 `.dsh/plans/test/screen/图*.png`（随签收提交入库）。
- 非阻塞边界如实保留：真实模型未直接改用户原始 testCLFCode（在一次性副本验证）；“按返回普通拒绝”的单独手工截图未单独做（超过60s非Allow已实机得到 ACCESS_DENIED denied1 对照）；InputHandler 事件级F12自动单测未补（真实人工 smoke 已通过）。签收不表示这些额外测试已执行。
- 全程未推送远端。

## 1. 已完成并验证的 C-high 能力

| 领域 | 已完成 | 代表提交 |
|---|---|---|
| Manager 生命周期/gate | Disabled/Starting/Ready/Stopping/Faulted；master/model/vision/helper 门禁；on/off 幂等、generation、旧结果丢弃、revision 快照、listener、无自动重启 | `2ec0b5c` |
| 窗口/截图 | listWindows opaque token + 私有 raw 映射 + 元数据净化；逐次确认/denied；Captured Observation；失败不返假图 | `3819f13` `f55b815` |
| 交付/回合 | manifest 仅匹配当前 generation+seq+path+source/size 才 Captured→Armed；onResponseFinished 仅过期绑定 id；onTurnEnded 六因关闭 | `201e2ba` |
| 四类输入 | click/scroll/type_text/press_key 严格校验；Armed+responseId 一次性；Deny/Timeout denied+Close；Allow 后立即 Close；结果映射 partial/cancelled/uncertain/error/faulted | `0c680ea` |
| 真实后端 | `CLFComputerUseClientBackend` 包装 CLFCuaClient；scroll canonical client→screen；真实 helper/真实窗口端到端 | `3e5bf2a` |
| 配置/风险 | `computer_use.enabled=false` 默认；非法值 warning；`CLFToolRisk::ComputerUse=3`；旧安全策略 fail-closed | `68107db` |
| 工具 schema | 六核心工具、严格 schema/安全描述、条件注册；插件 risk 3/保留前缀拒绝 | `41c71a0` |
| Executor | ComputerUse 专用 gate（Manager 未装配/Disabled/非Ready 错误）；Ready 绕过旧策略；screenshot 内部 tag 图片经可信工具名抽取并剥离；结果语义分类、scheduler ok 与 ⚠/✗ 展示映射 | `beef26d` `20192ab` |
| 隐私摘要 | 所有 `computer_` 工具 keyParam 仅 action+合法 token，绝不回退原文/正文 | `bba1a24` |
| AgentLoop/main 接线 | main 按配置装配真实 backend/manager/observer/六工具；`/vision` setter、`/model` 切换自动同步 Manager gate 并关闭观察；`setComputerUseManager` 注入 Executor | `a6174f8` |
| TUI 命令 | `/computer [on|off|status]` 注册与行为；`/help` 同源；`/vision off/on`、模型切换清 Captured/Armed；非法参数不改状态 | `a6174f8` `48766f7` |
| 交互确认 | REPL 复用 ConfirmRequested 事件/终端确认条；安全提示渲染（动作类别/脱敏标题/应用/PID；无正文/按键/token/ESC）；等待结果三态 Accepted/Rejected/TimedOut，REPL 分别映射 Allow/Deny/Timeout | `b5925b4` 及本轮 |
| 自动化闭环 | mock HTTP 驱动真实 AgentLoop：模型 screenshot→Executor/Manager captured→请求体真实携图→manifest 自动 Armed→模型 click→最终答复；另有真实 helper+真实窗口端到端 | `50a480a` `3e5bf2a` |
| 输入/截图 Attempt/F12 | 四类输入与 screenshot 均 prepare 期确认并立即 Close旧观察→一次性 `CLFComputerUseAttempt`；run 期 execute；执行前 cancel 零 dispatch；在途 cancel 转发 `ICLFCuaBackend::cancelActive`（真实 ClientBackend→CLFCuaClient.cancelActive），输入保留 helper partial/终态；Executor PreparedCall 持 Attempt/截图Attempt仍走内部tag图片抽取；AgentLoop 注册活动 Attempt 供 F12 取消；pending 输入/截图确认 F12→Cancel（不拉黑 token、CUA_CANCELLED cancelled） | `e0dd64d` `5725b3f` 及后续 |

## 2. 最新实测

- Debug 全量构建 exit 0。
- `ctest --test-dir build -C Debug --output-on-failure -j6`：**60/60 passed，11.71s**（LIVE scroll/文件写入修复后实测）。
- `.\bin\Debug\CLFCode.exe --version`：`v0.10.1`，exit 0。
- `qa_CLFComputerUseManager`：**33 tests / 1036 asserts**；含真实 helper 端到端、mock AgentLoop 链与输入/截图 Attempt、执行前/在途取消并发/F12 Cancel 测试，连续5次独立运行全过。
- `qa_CLFComputerUseTools`：**7 tests / 194 asserts**。
- `qa_CLFCommandDispatcher`：**11 tests / 87 asserts**。
- `qa_CLFConfigLoader`：**9 tests / 93 asserts**。
- `qa_CLFSecurityPolicy`：**14 tests / 68 asserts**。
- C-low 自动化门禁时 10 个 `qa_CLFCua*` target 合计 **94 tests / 1561 asserts**（详见 C-low 报告）。
- 曾遇一次并行全量 ctest 中既有 `qa_CLFPluginFileOps` 偶发失败；单独运行 17 tests/102 asserts 通过，立即重跑全量 60/60 通过；与本阶段改动未见关联，保留如实记录。

## 3. 尚未完成 / 未声称验收的缺口

### 执行器/Attempt（已纳入输入与截图）
- 四类输入与 screenshot 均已拆为 prepare 期确认/立即 Close + `PreparedCall::m_cuaAttempt` + run 期 execute/cancel；screenshot Attempt run成功安装 Captured 并经 Executor 可信工具名抽取带tag图片，仍可供下一请求 manifest→Armed。
- 自动化覆盖输入/截图执行前取消零 dispatch、execute 幂等；输入在途 cancel 返回 helper partial CANCELLED；**screenshot 在途 cancel 专项并发测试已补**：cancel 待定 uncertain/null，backend.cancelActive恰1次，helper CANCELLED(error)终态保留且不安装假 Captured，execute/cancel幂等，Manager仍Ready/denied0。
- F12 已接入 InputHandler/AgentLoop 活动 Attempt：无确认时取消当前 Attempt，在途转发 backend.cancelActive；输入与 screenshot pending 确认时 Manager `inputConfirmationPending`→REPL根据Cancel标记返回 `CLFCuaConfirmDecision::Cancel`，Manager 关闭观察、**不拉黑 token**、not-ready `CUA_CANCELLED/cancelled`。**真实 FTXUI 终端人工 F12 smoke 已由用户实机完成并通过**（screenshot/type_text pending F12→CANCELLED denied0；同 token 重试成功；非Allow→ACCESS_DENIED denied1；图1–14）；InputHandler 事件级自动测试仍未补。
- REPL 60s 超时现已经 `CLFEventBus::publishRequestAndWaitResult` 区分 TimedOut→Manager Timeout（用户拒绝仍 Deny）；未做真实等待60s的终端 smoke。
- 并发/取消后 partial 结果已由 Manager 映射并测试；UI 实时状态事件/徽标仍只最小命令与最终 ToolFinished 文案。

### TUI/实机
- 真实 FTXUI 终端人工确认条/F12 smoke 已通过（`.dsh/CUA-LIVE-验证报告.md §7`，`.dsh/plans/test/screen/图1–14` 本地截图）：正向 screenshot Allow/真实视觉读取；screenshot pending F12 Cancel；type_text pending 确认条无正文明文且 F12 Cancel `CANCELLED dispatched false`；status denied0；同token重试 captured；非Allow/超时→ACCESS_DENIED denied1。自动化侧的 InputHandler 事件级F12单测仍未补（人工实机证据已存在）。
- `/computer` 的真实启动→Ready→人工确认条→Armed→动作确认→关闭全链路已由上述人工 smoke + QA-only `CLF_CUA_LIVE_AUTOTEST=1` 真实 API/视觉模型 LIVE 证据覆盖。
- 状态事件/状态徽标/实时刷新仅最小命令与最终 ToolFinished 文案，未完成完整视觉与状态恢复。

### 整体验收
- **真实 DeepSeek API + 真实视觉模型 LIVE 已运行并通过主要交互链**：真实模型经六工具对 WinForms TextBox 实际 list/screenshot/视觉读取/click/type_text/press_key Enter/computer_scroll 向下与向上均验证生效（独立 TextBox 文本与 firstVisible 0→21→3 观测）。真实模型在一次性 testCLFCode 副本创建文件经 SHA-256 快照验证通过。LIVE 发现并修复键盘消息误发顶层/缺 WM_CHAR，以及 `--project-root` 未切换 cwd 导致相对路径文件工具误写启动目录。详情见 `.dsh/CUA-LIVE-验证报告.md`。**尚未做**：真实 FTXUI 终端人工确认条/F12 手工 smoke；未直接修改原始 testCLFCode（用完整一次性副本保护）；未签整体验收。
- E2E 代表应用、完整 HT 身份/ACL/并发锁细分、正式总验收报告与签署未完成。
- `config/README.md`/模板已加 `computer_use.enabled`，但完整用户文档/排障/取消键说明仍待补。

## 4. 接手建议

1. 先读 `.dsh/PROGRESS.md` 最新 Round 记录及本报告。
2. 真实 TTY 下的 TUI F12/确认条人工 smoke 已完成；用户可审阅 `.dsh/CUA-LIVE-验证报告.md` 与截图后决定是否签整体验收 PASS（本报告不代签）。
