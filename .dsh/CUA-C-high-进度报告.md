# CUA C-high 阶段进度报告（非整体验收 PASS）

- 状态：**进行中，未签整体验收 PASS**；本文件如实记录已完成接线、自动化证据与剩余缺口。
- 分支：`feat/cua-low`；未推送远端。
- 当前 HEAD：`50a480a`（本报告提交后见 `git log -1`）。
- 前置：C-low 自动化门禁已通过，正式证据见 `.dsh/CUA-C-low-验证报告.md`（提交 `3ff6365`）。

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
| 输入 Attempt/F12 | 四类输入 prepare 期确认并立即 Close→一次性 `CLFComputerUseAttempt`；run 期 execute；执行前 cancel 零 dispatch；在途 cancel 转发 `ICLFCuaBackend::cancelActive`（真实 ClientBackend→CLFCuaClient.cancelActive）并返回 helper 真实 partial/终态；Executor PreparedCall 持 Attempt；AgentLoop 注册活动 Attempt 供 F12 取消；pending 输入确认 F12→Cancel（不拉黑 token、CUA_CANCELLED cancelled） | `e0dd64d` 及后续 |

## 2. 最新实测

- Debug 全量构建 exit 0。
- `ctest --test-dir build -C Debug --output-on-failure -j6`：**60/60 passed，14.25s**（Attempt/F12 切片实测）。
- `.\bin\Debug\CLFCode.exe --version`：`v0.10.1`，exit 0。
- `qa_CLFComputerUseManager`：**30 tests / 949 asserts**；含真实 helper 端到端、mock AgentLoop 链与 Attempt 取消/并发/F12 Cancel 测试。
- `qa_CLFComputerUseTools`：**7 tests / 194 asserts**。
- `qa_CLFCommandDispatcher`：**11 tests / 87 asserts**。
- `qa_CLFConfigLoader`：**9 tests / 93 asserts**。
- `qa_CLFSecurityPolicy`：**14 tests / 68 asserts**。
- C-low 自动化门禁时 10 个 `qa_CLFCua*` target 合计 **94 tests / 1561 asserts**（详见 C-low 报告）。
- 曾遇一次并行全量 ctest 中既有 `qa_CLFPluginFileOps` 偶发失败；单独运行 17 tests/102 asserts 通过，立即重跑全量 60/60 通过；与本阶段改动未见关联，保留如实记录。

## 3. 尚未完成 / 未声称验收的缺口

### 执行器/Attempt（部分完成）
- 四类输入已拆为 prepare 期确认/立即 Close + `PreparedCall::m_cuaAttempt` + run 期 execute/cancel；自动化覆盖执行前取消零 dispatch、在途 cancel 转发与 helper partial CANCELLED 终态、execute 幂等。
- **screenshot 仍走 handler 内同步确认/执行**，尚无 screenshot Attempt；`computer_list_windows` 保持无确认。
- F12 已接入 InputHandler/AgentLoop 活动 Attempt：无确认时取消当前输入 Attempt，在途转发 backend.cancelActive；四类输入 pending 确认时 Manager `inputConfirmationPending`→REPL根据Cancel标记返回 `CLFCuaConfirmDecision::Cancel`，Manager 关闭观察、**不拉黑 token**、not-ready `CUA_CANCELLED/cancelled`。**screenshot 仍同步且不设置inputConfirmPending，F12 在截图确认阶段仍按 Deny**；未做真实 FTXUI 手工 F12 smoke/事件级自动化。
- REPL 60s 超时现已经 `CLFEventBus::publishRequestAndWaitResult` 区分 TimedOut→Manager Timeout（用户拒绝仍 Deny）；未做真实等待60s的终端 smoke。
- 并发/取消后 partial 结果已由 Manager 映射并测试；UI 实时状态事件/徽标仍只最小命令与最终 ToolFinished 文案。

### TUI/实机
- 未在真实 FTXUI 终端手工选择确认条做 smoke；现有证据为提示纯函数测试、REPL 编译接线、命令行为测试。
- `/computer` 的实际启动→Ready→截图确认条→Armed→动作确认→关闭全链路只在自动化测试（含 mock HTTP/真实 helper）覆盖，未做人工 LIVE。
- 状态事件/状态徽标/实时刷新仅最小命令与最终 ToolFinished 文案，未完成完整视觉与状态恢复。

### 整体验收
- 真实 DeepSeek API + 真实视觉模型 LIVE 未运行（自动化用脚本 HTTP 与伪 PNG 头；真实 helper 截图另有实际窗口 PNG 用例）。
- E2E 代表应用、完整 HT 身份/ACL/并发锁细分、正式总验收报告与签署未完成。
- `config/README.md`/模板已加 `computer_use.enabled`，但完整用户文档/排障/取消键说明仍待补。

## 4. 接手建议

1. 先读 `.dsh/PROGRESS.md` 最新 Round 记录及本报告。
2. 如需完整取消语义：把 screenshot 也纳入 Attempt（pending Cancel 已支持输入类），再补 TUI F12 实机 smoke。
3. 再做真实 FTXUI 手工 smoke 与真实 API LIVE，记录证据并决定是否签整体 PASS。
