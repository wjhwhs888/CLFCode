# 共享异步任务底座与后台 shell 验证报告

- **日期**：2026-12-16
- **实现提交**：`34c9c00`（master，基于 `fef46f6`；测试方案已获用户“批准”）
- **依据**：`.dsh/plans/design/设计-共享异步任务底座与后台shell.md`（已批准）；`.dsh/plans/test/测试-共享异步任务底座与后台shell.md`（已批准）
- **结论**：**B1/B2 自动化验证 PASS**：Debug 构建 exit 0；全量 ctest **64/64 passed，11.82s**；`--version` = `v0.11.0` exit 0。**不等于产品验收签认**：真实 API/真实 FTXUI 人工 smoke（BM-01～06）未执行，P2/部分 BR 仅逻辑或部分自动覆盖（见 §五）。

## 一、实现落点

| 模块 | 文件 | 内容 |
|---|---|---|
| B1 底座 | `src/CLFCore/CLFAsyncTaskManager.hpp/.cpp` | 稳定随机 `prefix-8hex` id、Running→Finishing→Terminal、终态恰一次、取消旗标/来源/handler、入队前 `m_onTerminal` 持久化、锁外 wake、`takeCompletions` 不 join、`cancelAllAndJoin`、`discardCompletions`、`activeCount/hasPendingWork/waitForIdle`、`reapFinished` |
| B2 管理器 | `src/CLFCore/CLFBackgroundShellManager.hpp/.cpp` | `CLFBackgroundShellOptions` clamp/配置映射、`CLFBackgroundShellResult`、label 净化、通知格式/头尾截断、映射 runner 结果、`m_onLaunched` 写 `background_job_launch`、`m_onTerminal` 先写 `background_job_finish` 再入队/唤醒、启动时捕获父会话文件、`reconcileSession`/`takeRecoveredNotices` |
| 后台工具 | `src/CLFTools/CLFBackgroundShellTool.hpp/.cpp` | `registerBackgroundShellTools`：manager 非空才注册唯一 `run_command_background`（risk=Command、独占、schema command/cwd、description 引导）；handler 校验 JSON/command/cwd 边界后 launch，立即返回 `success/taskId/content` |
| 进程执行 | `src/CLFTypes/CLFProcessRunner.*` | `CLFExecSpec` 末尾追加 `m_noTimeout`（默认 false）；`run` 仅对 true 跳 deadline；后台 worker 复用现有 Job Object/输出限额/取消轮询/UTF-8 归一，不复制杀树逻辑 |
| 通知/落盘 | `src/CLFTypes/CLFTypes.hpp`、`CLFEvents.hpp`、`CLFAgentLoop.*`、`CLFMessageCodec.*`、`CLFSessionManager.*`、`CLFSessionWriter.*`、`CLFSessionReplayer.cpp` | 追加 `CLFBackgroundJobNotice`、`CLFTurnInput.m_jobNotices`、`CLFAgentEvent.m_jobNotices`；prepareTurn 顺序 subagent→job→user；writer 落 `subtype=background-job-notice`；replayer `m_origin` 透传；`background_job_launch/finish` 行；append 与 copyLines 共用锁 |
| Repl/唤醒 | `src/CLFTUI/CLFRepl.*`、`CLFInputHandler.cpp`、`CLFAsyncSubmit.*`、`CLFCommands.cpp`、`CLFCommandDispatcher.hpp`、`CLFTerminalEventAdapter.cpp` | `CLFBackgroundNoticeQueue` pending/inflight/retry≤2；`setOnIdle`；仅 `Event::Custom` idle 时 poll；50ms 定时器兜底；Wake latch；autoWake off 摘要+pending；普通输入/合成回合注入；`/background list|on|off|kill`、`/clear`/`/resume`/`/exit` 生命周期；`HistoryUser` 后台通知弱化行 |
| 配置/文档 | `config/agent_settings.json`、`config/README.md`、`README.md`、`CHANGELOG.md`、`CLFConfigLoader.cpp`、`CLFTypes.hpp`、`main.cpp` | 五键默认/解析/模板、说明文档；交互模式创建 manager + setSessionFileGetter + 注册工具 + 传 Repl；非交互不注册；`CLFAgentConfig` 末尾追加字段 |
| 测试 | 新增 `qa_CLFAsyncTaskManager.cpp`、`qa_CLFBackgroundShell.cpp`、`qa_CLFReplBackground.cpp`；扩写 `qa_CLFTurnOutcome.cpp`、`qa_CLFMessageCodec.cpp`、`qa_CLFSessionWriter.cpp`、`qa_CLFSessionReplayer.cpp`、`qa_CLFTerminalEventAdapter.cpp`、`qa_CLFConfigLoader.cpp`、`qa_CLFCommandDispatcher.cpp` | 见 §二/§三 |

## 二、实测结果（2026-12-16）

```powershell
cmake --build build --config Debug -j6
ctest --test-dir build -C Debug --output-on-failure -j6
.\bin\Debug\CLFCode.exe --version
```

| 项 | 实测结果 |
|---|---|
| Debug 全量构建 | exit 0（新增源全部编入，无 error/LNK） |
| 全量 ctest（最终） | **64/64 passed，Total Test time 11.82s，exit 0**（S0 后 61 目标 + 新 3 目标） |
| `CLFCode.exe --version` | `v0.11.0`，exit 0 |
| 新 `qa_CLFAsyncTaskManager` | **19 tests / 339 asserts** 全过 |
| 新 `qa_CLFBackgroundShell` | **26 tests / 355 asserts** 全过（含真实 Windows 进程） |
| 新 `qa_CLFReplBackground` | **5 tests / 70 asserts** 全过 |
| `qa_CLFCommandDispatcher` | 15 tests / 156 asserts 全过（原 12→新增 M12～M15；`/background` 已入 `kAllCommands` 注册序） |
| `qa_CLFTurnOutcome` | 12 tests / 183 asserts 全过 |
| `qa_CLFSessionWriter` | 11 tests / 140 asserts 全过 |
| `qa_CLFMessageCodec` | 19 tests / 98 asserts 全过 |
| `qa_CLFSessionReplayer` | 7 tests / 30 asserts 全过 |
| `qa_CLFTerminalEventAdapter` | 14 tests / 59 asserts 全过 |
| `qa_CLFConfigLoader` | 10 tests / 114 asserts 全过 |
| 旧回归 | 原 61 目标全部仍在并全过；`qa_CLFAgentLoop`/CUA/ProcessRunner 等均通过 |

## 三、用例覆盖摘要（实际自动化）

- **AB-01～19（`qa_CLFAsyncTaskManager`）**：launch id/时间/不阻塞、maxActive、非法 spec/前缀/50 ids 唯一、完成队列/result/时长/endedAt、take 不 join、异常/未 finish/传 Running 失败映射、重复 finish 忽略、cancel 强制 Cancelled/不入队不 wake/onTerminal、cancel 边界幂等、cancel handler 一次且锁外/先 cancel 后 set 立即调、wake 可重入/异常隔离/空回调/取消不 wake、顺序 onLaunched<work<onTerminal<入队/wake/Finishing 不误报 idle、hook 抛异常隔离、hasPendingWork/waitForIdle、cancelAll/cancelAllAndJoin/discard、析构 cancel exit 并 join、16 并发一半取消无重漏、状态串映射、result 在 manager 析构后仍有效。
- **BS-01～18（`qa_CLFBackgroundShell`）**：label 净化/中文/emoji 40 码点；notice Completed/Failed/空输出/转义/truncated；正文 500/600 字节 UTF-8 安全头 60% 尾 40%；options clamp 与 `CLFExecSpec.m_noTimeout/timeout/maxOutputBytes` 透传；maxActive 中文并发上限错误；fake cancel（含 ignore-cancel 返回成功仍强制 Cancelled）；exit0/非0/launchFailed/timedOut/errorKind/truncated 映射；fake runner 抛异常；真实 Windows echo、exit7、长 ping 取消（3s 内 active0、无完成、无哨兵写入）、取消后再启动、maxRuntime=1s 超时 Failed、真实 maxActive、3000 行大输出截断头尾、长 ping `cancelAllAndJoin("exit")` 幂等、stderr/exit2；真实测试后全部 cancelAllAndJoin/析构清理。
- **BP-01～10/BR-Q**：launch/finish 行字段（finish 不含 stdout/stderr）；reconcile 孤儿→“运行期中断，结果不可信”、finish 未送达→“已结束但结果未送达/输出不可恢复”、cancelled 静默、已交付 turn taskId 静默、坏行/无 launch finish/未知 status 忽略、不 wake；落盘先于 work、先于入队/wake（runner 与 wake 回调读文件验证）；落盘失败仅 warn 不影响完成；启动后 getter 改 B 仍写 A；旧文件/缺失文件空；无 active file 仍内存完成；通知队列 pending→inflight→commit、retry≤2 后 drop、clear。
- **BN-01～05**：job notices 在 subagent 后/user 前入 context、TurnStarted.m_jobNotices 一致、请求体不带 subtype/taskId；空文本仅 job 通知无空 user；writer turn 行 sub→job→user→assistant、仅 job 空终态也写、uncommitted 清空不串下轮；codec background-job-notice 往返、普通/旧文件兼容；replayer HistoryUser.m_origin 透传、adapter 渲染后台通知历史弱化行不冒充用户。
- **BC-01～07**：null manager 不注册、恰一个 Command/独占/schema/description；各类非法参数和 cwd 越界返回 success:false 且零启动；handler 实机回执（fake 门控时 <500ms 返回 taskId/content，随后可完成）；Analyze blocked、Edit 确认拒绝零启动、允许后启动（确认回调计数）；config 五键默认/显式/错类型/缺省；`/background` 空/active/on/off/kill 未知/成功/bogus/`/help`；`/clear` `/exit` cancelAllAndJoin、`/resume` 无参数不取消、`/resume <n>` 成功先 join、reconcile 的 deferred 可 `takeRecoveredNotices`。M15 验证 `CLFAsyncSubmit::setOnIdle` 在 `busy=false` 后调用且异常隔离。
- **BR-01/02/03/06/07（`qa_CLFReplBackground`）**：autoWake=true poll 取完成→一次合成回合注入 job notice→提交清空不重复；autoWake=false 打印摘要不开回合、下次普通输入注入 job notice 于 user 前；busy 时 poll 返回 false 不 drain、idle 再 poll 正常唤醒；off pending→`/background on`→再 poll 才开合成；`/clear` 清 pending/上下文，旧通知不注入新会话。

## 四、行为与边界确认

- 前台 `execute_command`/`tools.command` DLL/`CLFPluginApi` 未改；`m_noTimeout` 默认 false，旧 ProcessRunner 超时行为不变（回归通过）。
- 后台工具是宿主注册（仅交互模式 main 装配），无 ABI 改动；risk=Command 走既有安全门（Analyze blocked/Edit confirm 实测）。
- 用户取消进入 Cancelled：base 强制、不入完成队列、不 wake、仍调用 onTerminal 落 `cancelled` finish 行；自动唤醒只对 Completed/Failed。
- `/clear`、`/resume`、`/exit` 都先 cancelAllAndJoin 再清队列（design 自审 f3520c6 的竞态修订已实现）；`/background kill` 异步受理不假称已终止。
- 后台任务结果/通知不进入父总线由 worker 发布；仅主线程/asyncSubmit worker 消费完成队列。
- `README/config/README/CHANGELOG` 已反映新工具/命令/配置；`VERSION` 保持 v0.11.0 未升。

## 五、未执行/未完全自动覆盖（不写成 PASS）

- **BM-01～06 真实 FTXUI 人工 smoke 未执行**：真实终端中 auto-wake 动画/确认条期间完成/busy/ESC 行为、真实 API 让模型主动调用后台工具、退出实机无残留等需要用户在场/真实 API 授权；本轮未调用真实 API。
- **BR-04 确认条激活期不 poll** 未做自动 e2e（需真实 Terminal/确认条）；由 InputHandler 条件与代码路径保证，留人工 BM。
- **BR-05** 仅用 `CLFBackgroundNoticeQueue` 单测覆盖 retry/drop 状态机；未在 Repl 中注入连续 uncommitted 失败端到端。
- **BP-09/BR-07 的 `/resume` Repl deferred 注入**：manager reconcile/takeRecovered、cmdResume、queue 各自自动覆盖；Repl 从 recovered 取 notice 入 pending 并随后注入的整链没有单独 e2e 测试（代码路径简单，人工/后续可补）。
- **BS-19（P2 压力）未执行**；**BP-11（copyLines 并发写）**共用 appendMutex 已实现但未做压力自动测试。
- 上述未过项不影响 B1/B2 核心自动化 PASS，但**不宣称 B 已获用户签收**、不宣称 UI 活动条/F2/`/tasks` 完成（仍属长期 UI 专题）。
