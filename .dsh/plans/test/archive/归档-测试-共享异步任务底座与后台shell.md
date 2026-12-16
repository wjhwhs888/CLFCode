状态：已批准

# 测试-共享异步任务底座与后台 shell

- **日期**：2026-12-16
- **被测设计**：`.dsh/plans/design/设计-共享异步任务底座与后台shell.md`（**已批准 2026-12-16**，用户“继续”；冻结 `e930a59` + 自审 `f3520c6`）
- **上游分析**：`.dsh/plans/analysis/分析-共享异步任务底座与后台shell.md`（已批准）
- **测试基线**：master `f3520c6`，S0 后 Debug 全量 ctest **61/61 passed**、`--version` v0.11.0。本方案已获用户 **“批准”**（2026-12-16），可进入 B1/B2 实现与验证；实现结果另落报告，未执行的用例不写 PASS。
- **范围**：B1 `CLFAsyncTaskManager`、B2 `CLFBackgroundShellManager`、后台 shell 工具/安全/配置/命令、通知注入与 writer/codec/replayer、落盘/对账、Repl 唤醒状态逻辑、真实 Windows 进程取消/清理、旧回归。**不含** UI 活动条/F2/`/tasks` 实现、完整日志文件、subagent S1、S4b 非交互、POSIX 验证。
- **判定原则**：以确定性断言/真实进程句柄/真实写入文件为证；不用固定长 sleep 判通过（等待用条件变量或 ≤2s 有界轮询）；SKIP/BLOCKED/未执行不写成 PASS；每个用例记录实际断言数/耗时/退出码；测试失败先回退或明确保留证据，不修改产品语义“凑绿”。

---

## 一、分层、目标与命令

| 层 | 内容 | 载体/命令 |
|---|---|---|
| L1 单元/集成 | B1 底座状态机/队列/并发、B2 映射/格式化/配置/工具/命令/落盘/Repl 纯状态 | ctest 新 `qa_CLFAsyncTaskManager`、`qa_CLFBackgroundShell`；扩写 `qa_CLFConfigLoader`/`qa_CLFMessageCodec`/`qa_CLFSessionWriter`/`qa_CLFSessionReplayer`/`qa_CLFTerminalEventAdapter`/`qa_CLFTurnOutcome`/`qa_CLFCommandDispatcher` |
| L2 真实进程（Windows） | 后台 shell 真进程运行/退出/取消杀树/超时/大输出/并发限额/退出清理 | `qa_CLFBackgroundShell` 内 `_WIN32` 段（fake runner 测映射，真实 runner 测 OS 语义） |
| L3 交互人工 | 真实 FTXUI auto-wake/busy/确认期/关闭开关/命令/退出 smoke | 人工步骤记录（需要真实终端；不冒称自动 PASS；真实 API 调用另需用户授权/控制次数） |
| 回归门 | 构建、旧 61 目标、`--version` | Debug：`cmake --build build --config Debug -j6`；`ctest --test-dir build -C Debug --output-on-failure -j6`；`.\bin\Debug\CLFCode.exe --version` |

执行顺序建议：先只读测试方案评审；实现按 B1→B2→UI 接入→文档分切片，每切片本地可回退提交，最后全量回归并落报告。真实 API 默认 **不调用**；L3 需用户在场/另行同意费用与次数。

---

## 二、B1 共享异步任务底座 — `qa_CLFAsyncTaskManager`（不依赖真实 sleep 的确定性 fake work）

> 注入 fake `CLFAsyncTaskResult` 派生类与 cv 门控 `m_work`。所有“等待”用 `wait_for(≤2s)`；禁止靠网络/真实长延时。P0 为阻断，P1/P2 为补强。

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| AB-01 | P0 | `launch` 一个门控 work（不释放）；主线程计时返回 | 返回 true；outTaskId 匹配 `^job-[0-9a-f]{8}$`；单次 launch 主线程等待 < 500ms 且 work 仍被门控阻塞；`activeCount()==1`；`listTasks()` 恰 1 条 Running，kind/label/startedAt 非零、durationMs=0 |
| AB-02 | P0 | `maxActive=2`，启两个门控任务后再发第 3 个；finish 其中一个 Completed 后第 4 次 launch | 第 3 个返回 false、error 含上限、activeCount 仍 2、无线程/无完成；一个终态后新 launch 成功（activeCount≤2） |
| AB-03 | P0 | 非法 spec：空 m_work；非法/空 idPrefix 净化；`setMaxActive(0)`；连续 launch/finish 50 次记 id | 空 work 返回 false 有 error 不登记；非法 prefix 被净化/拒绝且不崩；maxActive=0 等效 1（第 2 个被拒）；50 个 id 互不重复且格式合法 |
| AB-04 | P0 | 正常 work 调 `ctx.finish(Completed,"done",result)` | `takeCompletions()` 恰 1 条：status Completed、detail done、durationMs≥0、endedAt≥startedAt、result 动态类型/内容可读；activeCount 0；二次 take 空；hasCompletions 前 true 后 false |
| AB-05 | P0 | work：先 finish(Completed)，然后继续阻塞在门控；主线程此时 take | `takeCompletions()` 不等待 worker 收尾，在门控未释放时（<500ms）返回该完成；worker 仍阻塞不误报 active0 或 take 卡住；释放门控后析构正常 join |
| AB-06 | P0 | 三种失败：work 抛 `runtime_error("boom")`；work 正常直接 return 未 finish；work 调 `finish(Running)` 后 return | 前两者各得 Failed：detail 分别含 `exception: boom`、`ended without terminal state`；`finish(Running)` 返回 false 且不产生完成，包装再补 Failed；每次仅 1 个终态 |
| AB-07 | P0 | 正常 finish(Failed,"x",nullptr)；重复 finish(Completed) | 第一次 true，队列 1 条 Failed detail x result 空；第二次 false，不新增队列/不改状态；重复 finish 同状态同样 false |
| AB-08 | P0 | 门控 work 轮询 `ctx.cancelRequested()`；主线程 `cancel(id,"kill")` 后释放/由 work 调 finish(Completed 或 Failed) | cancel 返回 true；ctx 看到 cancelRequested=true、cancelSource="kill"；worker 的 finish 被强制 Cancelled（即使传 Completed）；**不入队、不 wake**；activeCount 回 0；取消后 natural完成/失败不转型 |
| AB-09 | P0 | 对已完成 id cancel；对不存在 id cancel；对同一运行中 id cancel 两次 | 已完成/未知返回 false 不改状态；第一次 true 后第二次 false、cancel handler 不被再次调用；Cancelled 终态详情含 cancelled 来源（可由 onTerminal 记录断言） |
| AB-10 | P0 | work 注册 `setCancelHandler` 回调并记录；cancel 两次；另一任务先 cancel 再 setCancelHandler | 注册后 cancel：handler 恰一次且锁外（回调内可调用 activeCount/listTasks 无死锁）；重复 cancel 不再调；先 cancel 后 set 立即调用一次；`setCancelHandler(nullptr)` 安全清理 |
| AB-11 | P0 | 设置 wake 回调计数并令其内部调用 activeCount/listTasks；两个任务 Completed/Failed；另令回调抛异常；取消任务完成；setWakeCallback(nullptr) 后完成 | 每个入队终态恰一次 wake，全部在终态入队之后、锁外可重入查询；取消不 wake；回调抛异常被 catch，任务变 Failed/completion 仍可 take；null 回调安全不崩 |
| AB-12 | P0 | 注入 onLaunched/onTerminal 记录顺序；onTerminal 用 cv 阻塞；期间主线程查状态；释放后查队列 | onLaunched 在 work 首次运行前恰一次；onTerminal 在完成入队/wake 前恰一次，拿到的 info 为终态；阻塞期间 activeCount=1、listTasks 显示 Running、hasCompletions=false、waitForIdle 不返回、cancel 返回 false；释放后有一次完成且 wake 在 onTerminal 返回之后；Cancelled 也调用 onTerminal 恰一次（但无入队/wake） |
| AB-13 | P0 | onLaunched 抛异常；onTerminal 抛异常；各正常启动/完成 | 异常仅 warn，不逸出 launch/worker；work 照常运行；onTerminal 抛异常仍公开终态、入队、wake |
| AB-14 | P0 | 初始/运行中/完成未取/取后：hasPendingWork、hasCompletions、waitForIdle（另一线程） | 初始 false、waitForIdle 立即返回；运行中 both true，waitForIdle 阻塞到终态入队；完成未取 hasPendingWork=true/hasCompletions=true/activeCount=0；waitForIdle 在 active0 时返回（允许未取完成）；take 后无活跃无完成→hasPendingWork=false |
| AB-15 | P0 | 两门控任务 `cancelAll("resume")` 后门控释放/等待 `cancelAllAndJoin("resume")`；第三个任务正常跑完入队后 `discardCompletions` | cancelAll 返回 2、两任务均见 source resume、无入队/wake；cancelAllAndJoin 返回后 activeCount0、无完成队列、worker 全部已退出（计数器）、再次调用幂等；discardCompletions 只清队列不影响另启的运行中任务 |
| AB-16 | P0 | 作用域内 launch 一个取消前不会退出的门控 work，直接离开作用域（析构） | 析构取消并 join：work 看到 exit source、结束标志置位、destroy 返回 <2s、无死锁/异常；重复显式 cancelAllAndJoin 后析构安全 |
| AB-17 | P1 | 并发压力：maxActive=16，16 个门控/短任务并发，一半 cancel，完整收取 | 不崩溃/不死锁；每个终态至多一次；Completed/Failed 数量 + Cancelled 数量=任务数；队列无重复 id；activeCount 最终0；wake 数=入队完成数 |
| AB-18 | P1 | `CLFAsyncTaskStatus` 字符串互转全枚举 + 未知串 | running/completed/failed/cancelled 往返相等；未知返回失败/不崩（具体 API 纯函数） |
| AB-19 | P1 | `takeCompletions` 返回 result shared_ptr 后 manager 析构 | 返回的 shared_ptr 仍有效可读；不悬垂（无 weak 依赖） |

---

## 三、B2 后台 shell 管理器与格式化 — `qa_CLFBackgroundShell`

### 3.1 纯函数/映射（fake `CLFBackgroundRunner` 注入，不碰真实进程）

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| BS-01 | P0 | `makeBackgroundJobLabel`：含 `\r\n\t`、首尾空格、连续控制符、纯空白、超长中文/emoji、ASCII 长串 | 控制符折为空格；首尾裁剪；空→`"command"`；≤40 Unicode 码点且 UTF-8 合法（不劈代理对/中文）；确定性 |
| BS-02 | P0 | fake runner 返回 exit0 + stdout/stderr；exit非0；launchFailed；timedOut；返回超时/异常 | 映射：cancelRequested/interrupted→Cancelled detail `cancelled(<source>)`；launchFailed/timedOut→Failed（timeout detail 含 `timeout after Ns`）；其余含 exit 1/42 等→Completed detail `exit N`，result 保留 exitCode/stdout/stderr/errorKind/truncated；无非法状态 |
| BS-03 | P0 | `formatBackgroundJobNotice` 对 Completed/Failed 不同输出/空输出/仅 stderr/truncated | 含 `[系统通知]` 非用户发言提示、`<task-notification id="job-…" ... status="completed|failed" exit_code=… duration=…>`、label、stdout/stderr 通道标注；空输出含状态/exit/duration；Cancelled 不应被格式化（或调用方不调用，不会生成自动通知） |
| BS-04 | P0 | 通知正文长度：stdout 20,000 ASCII 与中文长串；恰好≤/大于 `m_noticeMaxChars` | >上限时头 60% + `…（输出已截断）…` + 尾 40%，UTF-8 合法，最终字符数≤上限（允许标记自身预算按设计）；`truncated="true"`；≤上限不变不误标；result.m_truncated 已 true 也带 truncated 属性 |
| BS-05 | P0 | fake runner 捕获传入 `CLFExecSpec`：options runtime 0 / 正数 / 超过3600，outputBytes 各种值，cwd | runtime=0→m_noTimeout=true；正数→false 且 timeout=clamp [1,3600]；m_maxOutputBytes=clamp[4KiB,1MiB]；m_command/cwd 原样；options maxActive clamp（0→1 等）行为符合 |
| BS-06 | P0 | `maxActive`：options=1，首个 fake 门控；launch 第二个与非法 command（空/纯空白） | 第二个 false error 含并发上限、无新任务；非法 command false；activeCount 仍1；首个完成并取走后再次 launch 成功 |
| BS-07 | P0 | fake 门控 runner 循环检查 isCancelled；shell launch→cancel("kill")；不提供 runner 结果前确认状态 | launch 快返；cancel true；fake 观察到 isCancelled、返回 interrupted；base 终态 Cancelled、无 take/wake；由 onTerminal 捕获 info，detail 含 kill；activeCount 最终0；如 fake 忽略取消自然返回结果但已 cancel→终态仍 Cancelled |
| BS-08 | P0 | `CLFExecResult` `m_truncated=true`；`m_errorKind="not_found"` + exit 1；`m_launchFailed=true` errorKind `not_found` | truncated 透传 result+notice 属性；not_found + 退出码仍有退出→Completed detail `exit 1`、result errorKind=not_found（不擅自 Failed）；launchFailed→Failed detail 含 errorKind |
| BS-09 | P1 | fake runner 抛 `runtime_error`；work finish 返回后异常？ | 异常被 base 包装 Failed `exception:…`，入队一次/wake一次；shell takeCompletions 可拿到 info Failed、result 空不崩 |

### 3.2 真实 Windows 进程（`_WIN32`，真实 `CLFProcessRunner::run`，用完必须 cancelAllAndJoin）

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| BS-10 | P0 | `launch("cmd /c echo CLF_BG_OK & exit /b 0")` 或等价 `echo CLF_BG_OK`；计时 launch；`waitForIdle()`；take | launch <500ms 返回合法 jobId；之后 Completed detail `exit 0`、stdout 含 `CLF_BG_OK`、stderr 空/符合、duration≥0；activeCount0；析构后无残留 |
| BS-11 | P0 | 真实命令显式非零退出 `cmd /c exit /b 7` | info Completed detail `exit 7`；result exitCode 7（不报成功假象，也不冒充 Failed）；stdout/stderr 可为空 |
| BS-12 | P0 | 真实长命令 `ping -n 30 127.0.0.1 >nul`（或等价≥10s 子进程）；launch 后 waiting in-flight；`cancel(id,"kill")`；计时到 active0 | cancel 返回 true；从 cancel 到 waitForIdle 返回 <3s；无完成队列、无 wake；activeCount0；take 空；后台子进程（含孙进程）已终止（可用命令写哨兵文件的方式：`ping ... >nul & echo done>sentinel`，取消后等待短暂时间 sentinel 不出现；避免假性只看父进程） |
| BS-13 | P0 | 真进程取消后同 manager 立即再启动 echo 命令 | 新任务正常 Completed；id 不同；说明取消不污染 manager/无僵尸线程 |
| BS-14 | P0 | options `m_maxRuntimeSec=1` 启动 `ping -n 20 127.0.0.1 >nul`；waitForIdle/take（有界） | 约≤3s 内终态 Failed、detail 含 `timeout after 1s`、result timedOut=true；无活跃；超时杀树同 BS-12 哨兵不出现 |
| BS-15 | P0 | options `m_maxActive=1` 启真实长 ping；第二 `launch("echo x")` 拒绝；取消/等第一个结束后第三 launch echo 成功 | 第二被拒 error 含并发上限且无任务/无线程；第一取消后 active0；第三 Completed；清理完毕 |
| BS-16 | P0 | 真实大输出：`for /l %i in (1,1,3000) do @echo CLF_BG_LINE_%i_xxxxxxxxxxxxxxxx`（options outputBytes=4096）；waitForIdle/take | result.m_truncated=true；stdout 含头尾标记 `中间输出省略` 且总长度有界（远小于原始输出，约≤m_maxOutputBytes+限额器开销）；头有 LINE 开头、尾有末行；UTF-8 合法；通知 truncated 属性 true |
| BS-17 | P0 | 真实 `/exit` 等价：长 ping 在跑（记录外部进程句柄由 runner 内部不可见；用哨兵文件验证不写 done）→ `cancelAllAndJoin("exit")`；再次 cancelAllAndJoin；析构 | 返回 <3s；active0/无完成；哨兵文件未出现；后续可安全析构；manager 使用真实进程期间不崩 |
| BS-18 | P1 | 真实 launch 输出 stderr 非空：`cmd /c "echo ERR 1>&2 & exit /b 2"` | info Completed exit2；result stderr 含 ERR、stdout 空/符合；通知同时体现 stderr 通道和 exit_code=2 |
| BS-19 | P2 | Real repeated cancel/launch 5 轮，不同打印量/退出码 | 无崩溃/无泄漏（active0），每轮 id 唯一；仅为 P2 压力 |

> 所有真实进程测试结束用 RAII/try-finally 保证 `cancelAllAndJoin("test")`，不让失败测试遗留 ping/sentinel；真实测试目标只能在 Windows 启用。

---

## 四、通知、turn、writer、replayer 集成

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| BN-01 | P0 | `CLFTurnInput{m_text:"hi", m_notices:[sub], m_jobNotices:[job]}` + Mock HTTP；runTurnEx；查 context/TurnStarted/请求 body | context 非 system 顺序：sub 通知→job 通知→user→assistant；job 消息 role=user、m_subtype=`background-job-notice`、m_taskId=`job-…`；TurnStarted.m_jobNotices 与该回合一致；请求体包含通知文本，不含 `background-job-notice`/`subtype`/`taskId` 字段名和 id 值；`m_inputCommitted=true` |
| BN-02 | P0 | `m_text=""`、仅 m_jobNotices 一条；runTurnEx Completed | context 中无空 user 文本消息；notice 先入；TurnStarted.m_text 空、m_jobNotices=1；正常 assistant 后；输入已提交；writer turn 行可写（见 BN-03） |
| BN-03 | P0 | writer（pumpOnce 手动）收 TurnStarted{m_jobNotices}+TurnFinished；另仅 jobNotices+空 TurnFinished；另 TurnStarted{m_jobNotices,ToolFinished}+TurnFailed；另未提交 Interrupted | turn 行消息先 background-job-notice（subtype/taskId）再 user再 assistant/tool；仅 notice+空终态也写 turn（messages≥1）；TurnFailed 行含 notice/user 无 assistant文本；未提交 Interrupted 不写行并清 `m_jobNotices`；下一 TurnStarted 不带旧 job/tool 状态；和 S0 subagent notices 混合同行前置顺序稳定 |
| BN-04 | P0 | `CLFMessageCodec` messagesToJson/FromJson + turn 行：background-job-notice subtype/taskId 往返；空字段不写；旧文件无字段仍解析空 | 往返字段一致；普通消息不出现 subtype/taskId；旧文件不报错；不破坏 S0 subagent-notice 用例 |
| BN-05 | P0 | `CLFSessionReplayer` 重放含 background-job-notice 的 turn 行；`CLFTerminalEventAdapter` render | 对应 HistoryUser.m_origin=`background-job-notice`；适配器渲染弱化为后台任务通知历史行，不显示成 `● 用户` 普通发言；普通用户/子代理通知旧行为不变 |
| BN-06 | P1 | 长通知/多通知同回合：两个 job completions 合成一次 turn 的 m_jobNotices（2 条），writer turn 行 2 条 notice 前导 | 两条各保留独立 taskId、顺序稳定；摘要/正文不丢尾（按上限）；空 m_text 无空 user |

---

## 五、落盘、对账与恢复

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| BP-01 | P0 | `CLFMessageCodec`/manager 序列化 background_job_launch/finish 行→追加临时 jsonl→读取；核对字段 | launch 行含 type/ts/taskId/label/command/cwd；finish 行含 type/ts/taskId/status/exitCode/durationMs/detail；未知字段不崩；JSON 合法 UTF-8（中文 label/command） |
| BP-02 | P0 | 仅 launch 行无 finish、无已交付 turn → `reconcileSession` | 返回 1 条 `CLFBackgroundJobNotice`：taskId 同，文本含 label/id、`运行期中断`、`不可信`；返回通知进 manager recovered/deferred，**不触发 wake**；不重新执行命令 |
| BP-03 | P0 | launch + finish(completed exit0) 未交付；launch+finish(failed) 未交付 | 各返回 1 条提示（文本含 taskId/label、`已结束但结果未送达`/`输出不可恢复`、exitCode/detail）；不自动 wake；不崩 |
| BP-04 | P0 | launch + finish(cancelled)；以及有已交付 turn 的 background-job-notice taskId | 两者都返回空（静默）；重复 reconcile 结果相同，不重复返回已交付 |
| BP-05 | P0 | finish 无 launch；坏 JSON/半截行/未知 status；同 id 两条 finish | 无 launch warn 且忽略；坏行不抛、不影响其它有效记录；重复 finish 取最后一条（确定性）或按设计记录 warn，不崩 |
| BP-06 | P0 | 注入阻塞 onTerminal：任务 Completed 后 observer 等待；检查 launch/finish 写入顺序与 wake 顺序 | onLaunched 写入先于 runner/work 开始；onTerminal 写入先于 take/wake（在 onTerminal 内/阻塞时 hasCompletions=false、activeCount=1）；释放后才有队列/wake；Cancelled 也写一条 finish(cancelled) 但不入队/不 wake |
| BP-07 | P0 | 让 finish 写盘失败（父文件只读/不存在/注入失败）与 launch 写盘失败；任务正常结束 | 失败仅 warn，不影响 worker 终态/入队/wake；activeCount0；无异常逸出；不写损坏其它文件 |
| BP-08 | P0 | launch 时 activeFile=A；任务运行中把 session getter 改 B / 清空 active；任务完成 | finish 行仍写 A（launch 捕获），B/新文件不被污染；reconcile(A) 可读到 finish；无 active 启动则两行都不写但仍可内存通知/完成 |
| BP-09 | P0 | manager `reconcileSession(oldFile)` 返回 deferred notices（并入 recovered 队列）；`takeRecoveredNotices()` 一次取走；验证不触发 wake；将返回 notice 用作 `CLFTurnInput.m_jobNotices` 跑 run/writer 落 turn 行；再 reconcile | 第一次 reconcile 返回 N 条 deferred notice，回调计数不增；`takeRecoveredNotices()` 一次取到同 N 条、再取空；注入后 turn 行含 background-job-notice.taskId；第二次 reconcile 返回空（已交付去重）；reconcile 不改 active 任务/不执行命令 |
| BP-10 | P0 | 旧会话文件（无 background_job_* 行、旧 turn 行无 subtype）读取/恢复/rereconcile | 无报错无通知；现有 `qa_CLFSessionManager/Replayer` 全回归通过；`loadJsonl` 未知/新类型跳过不破坏 |
| BP-11 | P1 | 与 `/resume` copyLines 并行 finish 写入（多线程/N 次）不出现撕裂 JSON 行 | 追加与 copyLines 共用锁后每行可解析/不半行丢（在实现测试中以线程并发写+copy 验证；若纯手动归入人工） |

---

## 六、工具、安全、配置、命令

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| BC-01 | P0 | `registerBackgroundShellTools(agent,nullptr)`；再传 manager | null 时不注册（工具数不变）；非空恰增 1 个 `run_command_background`；risk=Command、concludesTurn=false、concurrencySafe 空（独占）；description 含后台/不等待/不轮询/execute_command 前台；schema required command、cwd optional、additionalProperties=false |
| BC-02 | P0 | 直接调 handler：`""`、`{}`、非 JSON、command 非 string/空/空白、cwd 非 string、未知字段、cwd 越界 `../outside` | 全部返回 `success:false` 带可读 error；manager launch 计数 0、无线程/无文件/无确认弹窗；不崩不抛 |
| BC-03 | P0 | 注册工具（getTools 非空）；用 AgentLoop/mock HTTP 或直接 handler 调 `run_command_background({"command":"echo x"})` 配 fake 门控 runner | 返回 JSON success true、taskId 匹配 job-id、content 含 started；handler 在 fake 被门控完成前已返回（不等待）；manager activeCount1；把 fake 释放后 waitForIdle/take Completed |
| BC-04 | P0 | 通过真实 `CLFToolExecutor`/AgentLoop 策略：Analyze 模式调用、Edit 模式确认拒绝、确认允许、AUTO 模式 | Analyze/拒绝：不启动任何后台任务（manager activeCount0/wake 无）且工具结果表示 blocked/denied；允许/AUTO：确认后才启动；风险门沿用旧策略，工具本身不绕确认；前面注册的旧工具不受影响 |
| BC-05 | P0 | `qa_CLFConfigLoader`：默认 config、显式 5 个新键、旧配置缺省、错误类型（string for int、number for bool 等） | 默认 maxActive4/autoWake true/maxRuntime0/maxOutput262144/resultMax4000；显式解析正确；旧配置缺省不崩；错类型按既有 loader 忽略并 warn（不改成非法值） |
| BC-06 | P0 | `qa_CLFCommandDispatcher` `/background` 四形态空态、有 fake 门控任务时 list、kill 未知/具体、kill all、on/off 状态、bogus 参数、`/b` 前缀/`/help` 注册 | 空 list 文案；活动项含 id/label/Running/秒；kill 已知调用 cancel、未知提示且不崩；all 调用 cancelAll 数量；on/off 切换 manager autoWake 并输出状态；bogus/缺参不改状态；`/background` 出现在注册表和 /help；同步更新前缀候选/命令数量旧断言（记录为预期变更） |
| BC-07 | P0 | 经 dispatcher：`/clear` 时先有 fake/真实运行后台；`/resume <n>` 成功路径先取消并等；`/exit` 先 join 后清 activeFile | `/clear` 之后 activeCount0/无待完成/pending 清、旧任务终态不唤醒新会话；`/resume` 成功恢复后 manager 无旧 active 且 deferred notices 可达、无自动 wake；`/exit` 后 active0/无完成/activeFile 空；无 manager 时旧 cmd 行为不变 |
| BC-08 | P1 | `/background` 与 `run_command_background` 集成：模型 tool_call→handler 注册→实际 fake runner 完成→take/notice | 端到端 JSON/结果一致；`/background list` 在 active 时可见、结束后无 active（由管理/状态）；不需要真实 API |

---

## 七、Repl 后台唤醒状态逻辑（纯逻辑/可注入，尽量不依赖 FTXUI）

> 将 pending/inflight/retry/autoWake 的状态转换、摘要文本、bgNeedsPump 条件抽为可单测的纯逻辑或 `CLFRepl` 可注入 helper；真实 FTXUI 交互留 L3。不得用“手工 smoke 未见问题”替代自动状态机测试。

| ID | 级别 | 步骤 | 预期 oracle |
|---|---|---|---|
| BR-01 | P0 | autoWake=true、idle：投递 1 个 completion → poll 等价调用 | 取到 1 条 notice；pending 清空进 inflight；发起恰一次合成输入：m_text 空、m_jobNotices=该条；不打印用户回显；outcome committed=true → inflight 丢弃；再 poll 不重复注入 |
| BR-02 | P0 | autoWake=false、idle：completion 到达 → poll | 打印恰一行摘要（含 job/label/已完成或失败 + “结果将在下次输入时提供”）；不启动回合；pending 保留；同一通知不反复打印；随后普通 submit("hi") 的 `CLFTurnInput.m_text="hi"`+`m_jobNotices` 含该通知；提交成功清 inflight/pending 不再投 |
| BR-03 | P0 | busy 中 completion 到达；wake 回调/latch 被置；busy 期间 Custom 不 poll；结束后 setOnIdle 触发 | busy 期间不启动第二回合；完成后 onIdle 发出 Custom，idle poll 取队并启动恰一次合成回合；不丢通知 |
| BR-04 | P0 | confirm 激活时 completion/Custom；confirmation 结束后 onIdle/timer | 确认期间不 poll/不启动合成回合/不打断确认；结束后一次 poll 启动/打印，不丢；ESC 父中断不清 manager 后台任务 |
| BR-05 | P0 | 合成回合 outcome `m_inputCommitted=false`（摘要期/预取消）；重试计数 | inflight 移回 pending（不丢）；自动重试最多 2 次后 warn 丢弃且不无限唤醒；下一次成功提交后清空；日志含 warn 证据 |
| BR-06 | P0 | autoWake=false pending 存在 → `/background on`；再 off；bgNeedsPump 条件 | on 后 bgNeedsPump=true（由 50ms 定时器触发一次 Custom/poll 启动合成回合并清 pending）；off 时 pending 不再触发轮询，不留忙等 |
| BR-07 | P0 | `/clear`、成功 `/resume`、`/exit` 后 Repl 的 pending/inflight/retry 与 manager 待完成 | 全清空；/resume 新 deferred 来自 takeRecoveredNotices 且只进 pending 不自动唤醒；旧任务即使刚完成也不出现在新会话 |
| BR-08 | P1 | setOnIdle 回调异常；wake 回调多次重复；无 manager/null 回调 | 异常隔离不影响 asyncSubmit 标志；重复 wake 合并为一次 poll；无 manager 时旧 submit/命令/事件路径逐字保持 |
| BR-09 | P1 | Repl `replTurnOutputText` 回归 + 合成回合错误输出 | Error 一律 `[Error] `+m_error；Completed/CapReached 非流式全文、流式不打印；Interrupted 不打印（S0 R1 回归仍在） |

---

## 八、真实 FTXUI 交互人工（L3，未执行不记 PASS；需用户在场/同意）

| ID | 步骤 | 观察/证据 |
|---|---|---|
| BM-01 | 真实终端配真实 API（用户授权次数内）：让模型 `run_command_background` 启动约 3s 后输出标记的命令（如 `ping -n 4 127.0.0.1 >nul & echo CLF_BG_MANUAL_OK`） | 启动回执立即可见/父回合不阻塞；后台完成自动开启新回合，模型答复含标记/通知来源不冒充用户；无重复通知；截图/会话 jsonl |
| BM-02 | `/background off` 后同上完成；用户再输入下一句 | 完成只打印摘要不自动开回合；下一轮模型能看到通知内容（turn 行 background-job-notice 落盘） |
| BM-03 | 启动长 ping；ESC 中断父回合；`/background list`；`/background kill <id>`；再 list | ESC 后 list 仍 Running；kill 后条目消失；无自动模型回合/错误；后续可再启动 |
| BM-04 | 启动长 ping 后直接 `/exit`；或关窗口/正常退出 | 退出返回及时无残留 ping 进程；会话文件无未处理崩溃；再次启动正常 |
| BM-05 | Edit 模式调用后台工具：确认条拒绝 / 允许各一次 | 拒绝无任务；允许后启动；提示安全不泄敏；Analyze 被 blocked |
| BM-06 | 后台任务运行中 busy/确认条激活时完成（人工卡时序或慢工具） | 不并发开回合/不抢确认条；忙完/确认后恰一次处理；自动唤醒关/开行为符合观察 |

> 若真实 API 费用/环境不允许，BM 系列标 NOT RUN/BLOCKED 并如实报告；核心自动化 B1/B2 可通过即代码层交付，但不宣称人工交互验收 PASS。

---

## 九、追踪矩阵（设计条款 → 用例）

| 设计条款 | 覆盖用例 |
|---|---|
| §2.2 启动/ID/准入/不阻塞 | AB-01～03、BS-05～06、BC-03 |
| §2.2 终态恰一次/失败映射/包装异常 | AB-04、06～08、BS-02、08～09 |
| §2.2 取消/handler/幂等/清理 | AB-08～10、15～17、BS-07、BS-12～15、17 |
| §2.2 队列/wake/顺序/重入/异常 | AB-04～05、11～14、BS-07、BP-06 |
| §3 背景管理器 / label / 映射 / 限额 / 超时 | BS-01～09、BS-10～18 |
| §3.2 工具 schema/handler/cwd/风险 | BC-01～04、BM-05 |
| §4 通知类型/注入/格式/截断 | BS-02～04、BN-01～06 |
| §4.2 Repl 唤醒/pending/autoWake/retry | BR-01～09、BM-01～06 |
| §4.3 /background /clear /resume /exit | BC-06～07、BR-07、BM-02～04 |
| §5 m_noTimeout | BS-05、BS-12～15、全旧回归 |
| §6 落盘先于通知/对账/deferred | BP-01～11、BR-07 |
| §7 配置 5 键 | BC-05 |
| 旧行为不回归 | G0 全量旧 61、BC-04、BC-06 注释预期变更、BR-09 |

---

## 十、通过门槛与记录

- **P0 全部 PASS**；P1 尽量 PASS，未过需说明是否阻断；P2 可标未执行。任何 FAIL 不进入下一批/不合入 master。
- 必须保留实测：构建 exit code、ctest 总 passed/total 与时间、各新 target 的 tests/asserts、真实 Windows 进程结果/耗时、配置/命令/格式断言数、`--version` 输出。测试完成后新增 `.dsh/plans/test/报告-共享异步任务底座与后台shell验证.md`（实际数字以报告为准）。
- 旧回归：当前 61/61 保底全绿；允许因新命令注册/新字段默认/事件新增而同步更新**预期扩展断言**，不得删除旧覆盖或改旧行为。新测试 target 预期 `qa_CLFAsyncTaskManager`、`qa_CLFBackgroundShell`。
- `--version` 仍 `v0.11.0`（不升 VERSION）；不调用真实 API 除非用户明确授权 L3；不修改 `CLFPluginApi`/CUA；未改代码前本方案只是 draft。
- 自审：本方案覆盖设计 §一～§十的各项不变量与风险；对无法自动观察的 Repl/FTXUI 交互明确单列人工 L3；无“假的 PASS”项。设计若有变更须先回写本测试方案并重新获批后再实现。
- 自审补正（2026-12-16 draft）：BP-09 明确 `reconcileSession` 的返回值与 manager recovered 队列 / `takeRecoveredNotices()` 的关系；BP-06 明确 Finishing 阻塞期间 `activeCount=1`、`hasCompletions=false` 的 oracle，防止实现把落盘窗口误当空闲。
