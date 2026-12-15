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

## 2. 最新实测

- Debug 全量构建 exit 0。
- `ctest --test-dir build -C Debug --output-on-failure -j6`：**60/60 passed，11.73s**。
- `.\bin\Debug\CLFCode.exe --version`：`v0.10.1`，exit 0。
- `qa_CLFComputerUseManager`：**27 tests / 850 asserts**；含真实 helper 端到端与 mock AgentLoop 链，连续 5 次独立运行全过。
- `qa_CLFComputerUseTools`：**7 tests / 194 asserts**。
- `qa_CLFCommandDispatcher`：**11 tests / 87 asserts**。
- `qa_CLFConfigLoader`：**9 tests / 93 asserts**。
- `qa_CLFSecurityPolicy`：**14 tests / 68 asserts**。
- C-low 自动化门禁时 10 个 `qa_CLFCua*` target 合计 **94 tests / 1561 asserts**（详见 C-low 报告）。
- 曾遇一次并行全量 ctest 中既有 `qa_CLFPluginFileOps` 偶发失败；单独运行 17 tests/102 asserts 通过，立即重跑全量 60/60 通过；与本阶段改动未见关联，保留如实记录。

## 3. 尚未完成 / 未声称验收的缺口

### 执行器/Attempt（重点）
- 当前 CUA 工具在 Executor `run` 调 handler 后由 Manager 同步确认并执行；**尚未拆成** prepare 期预授权/确认、`PreparedCall::m_cuaAttempt`、run 期 Attempt 执行/取消的统一协议。
- F12 取消当前进行中的 CUA 确认/Attempt 未实现；ESC/Ctrl+C 仍走原 AgentLoop 中断路径。
- REPL 60s 超时现已经 `CLFEventBus::publishRequestAndWaitResult` 区分 TimedOut→Manager Timeout（用户拒绝仍 Deny）；未做真实等待60s的终端 smoke。
- 并发 Attempt/取消后 partial 结果与 UI 实时状态事件的完整集成未做。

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
2. 首先重构 Attempt：Manager 提供 prepare authorize/confirm→Attempt handle；Executor PreparedCall 持 Attempt；run 执行并可 cancel；并补 F12。
3. 再做真实 FTXUI 手工 smoke 与真实 API LIVE，记录证据并决定是否签整体 PASS。
