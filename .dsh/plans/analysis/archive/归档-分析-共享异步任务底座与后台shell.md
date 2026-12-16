状态：已批准

# 分析-共享异步任务底座与后台 shell

- **日期**：2026-12-16
- **基线**：master `e9b424b`（S0 已合并并记录；构建 61/61、v0.11.0）
- **上游已批准依据**：
  - `.dsh/plans/design/设计-subagent机制与实现.md` v3 §十：共享底座的定位、向底座提出的三条硬需求；§4.3/4.4：唤醒、取消、线程纪律是第二个消费者的现成参照。
  - `.dsh/plans/design/设计-UI界面信息显示优化.md` v1.2 §4.3、§4.2、§5.1–5.3：后台任务必须提供给 UI 的活动事实、终态通知与只读合同（UI 实现本身不属本批）。
  - 历史用户决定（`.claude/progress.md` 2026-11-05）：实现顺序**共享异步任务底座 → 后台 shell → subagent**；后台任务是刚需；自动唤醒默认开、可临时关闭；后台工具形态（参数式 vs 独立工具）尚未拍板。
- **结论摘要**：B 不是“给 execute_command 套一个 detached thread”，而是两条相依的工作线：**B1 共享异步任务底座**（进程内任务身份/状态/完成通知/唤醒入口/取消/回收/可观测的只读事实）与 **B2 后台 shell 第一消费者**（启动后立刻回执、独立运行、结束可见、可取消且退出无孤儿）。设计必须正面处理插件同步 ABI、进程树与输出捕获、唤醒丢失、持久化/崩溃顺序、退出级联和 UI 活动合同；不能靠定时器猜状态或直接复用阻塞的 `CLFProcessRunner::run` 而不改其生命周期。
- **批准记录（2026-12-16）**：用户在上轮汇报“B 分析 draft 已起草，待批准；请回复批准并给出 D-B1 取舍”后回复 **“继续”**，视为批准本分析并按建议推进：**D-B1 采用方案 B（独立宿主管辖后台工具，建议名 `run_command_background`，最终名由设计定）；D-B2 底座放 `clf_core`，只统一生命周期/通知/唤醒/取消/回收；D-B3 后台超时不自动继承前台短超时；D-B4 有界内存摘要 + 可选完整日志，首版不流式刷 stdout；D-B5 终态先落盘再通知、重启不重连旧进程；D-B6 ESC 不杀后台、显式取消/退出级联、用户主动取消不自动唤醒；D-B7 并发/保留默认保守且可配置**。
- **门禁**：本分析已批准，可进入设计；设计文档仍须批准后才可编写测试方案/进入实现。

---

## 一、要解决的问题

### 1.1 B1 共享异步任务底座

后续有两个已知消费者：后台 shell（本批第一个消费者）与 subagent Manager（S1 起第二个消费者）。两者都需要但不应该各写一套的东西：

1. **任务身份与注册表**：稳定 taskId/jobId、类型、标签、状态（Running → Completed/Failed/Cancelled，终态只发生一次）、开始/结束时间、结果摘要/诊断/用量或退出码等消费者扩展字段；活跃计数、列表查询。
2. **完成通知**：线程安全地把终态放入完成队列；前端主线程/无头 drain 可以取走；取完成项不能 join 工作线程（避免 UI 冻结与互锁）。
3. **唤醒**：任意后台线程在“任务终态已落定并记录之后”调用统一 wake 回调；回调只做线程安全动作（如 PostEvent），不直接触碰 UI/父上下文。
4. **取消与停止**：取消旗标/回调 + 有界等待；能表达“运行中被取消”“构造期被取消”“已自然完成后才收到取消”的竞争；退出/切会话时有取消全部并 join 的路径。
5. **回收与生命周期**：工作线程不 detach；完成后可回收、可析构；线程回收不在持锁或 UI 回调中 join；完成后不泄漏任务/结果。
6. **等待语义**：`activeCount()`、`hasPendingWork()`、`waitForIdle()`（无头 drain、UI quiesce、退出前判断共用）。
7. **崩溃/落盘顺序接缝**：至少能让消费者做到“先把 launch/finish 意图落盘，再允许通知/唤醒”；重启后能从消费者持久记录对账，不能把内存里的 Running 当还活着。
8. **只读可观测事实**：可映射到 UI 设计冻结的 `BackgroundJob` source 字段（id/label/kind/startedAt/状态/endedAt/detail；可选 progress），且只统计真实非终态的后台任务。

### 1.2 B2 后台 shell（第一消费者，做完整）

模型能启动一条长时运行的命令（dev server、watch、长构建、tail 等），工具必须**立即返回回执**而不是占住父回合/工具调度器；命令在后台继续运行并可被查询/取消。完成或被取消后：

- 父级/UI 得到权威终态（退出码、耗时、状态、输出摘要/错误诊断），不是从命令行文本、`&` 或超时猜测；
- 默认自动唤醒父级处理完成结果；关自动唤醒时排队，下次用户输入一起注入；后台任务不能用丢失的唤醒把界面挂住；
- 取消杀整棵进程树（已有 Job Object 能力）；正常退出/崩溃不得留下孤儿进程；
- 输出有明确上限/截断口径，不能让常驻任务的 stdout 无限占内存；
- 有可发现的任务列表/状态与至少一种取消入口；保持现有前台 `execute_command` 行为逐字不变。

**非目标（本批不做）**：跨机器/跨进程远程任务、重启后重新附着旧进程、结构化 outputSchema、模型选择/子代理 fork、UI 长期专题的完整实现、修 POSIX 未验证现状（可继续标注未验证，但不能把它当已通过）。

---

## 二、现状事实（代码证据）

| 事实 | 证据 | 对 B 的含义 |
|---|---|---|
| 工具 handler 是同步的 `std::string(const std::string&)`；scheduler 调度工具时等待 run 完成 | `src/CLFTypes/CLFTypes.hpp:177-197`；`src/CLFCore/CLFToolScheduler.*`；`src/CLFCore/CLFToolExecutor.*` | 工具调用栈不能挂到命令结束；后台“启动”必须在 handler 返回前只做准入+登记+起执行体并返回回执。也不能把恢复/取消回调留在 handler 的栈对象里。 |
| `execute_command` 由 `tools.command` 插件注册；`callTool` 是同步阻塞 ABI，`ctx/cb` 只在调用栈存活期内有效，回调必须在返回前完成；插件禁止在返回后异步补调 | `src/CLFPlugins/Command/CLFCommandPlugin.cpp:53-86`；`src/CLFPluginApi/CLFToolApi.hpp:1-25,59-87`；`src/CLFTools/CLFPluginTools.cpp:96-168` | 不能在插件 handler 里起线程后保存 `ctx/cb/provider`；不能改同步 ABI 语义来等异步回调。实现后台 shell 不能依赖插件在启动后继续存活。 |
| 现有前台命令实现：`executeCommandToolHandler` 校验 cwd、clamp timeout（默认 120s / 上限 600s），调 `executeCommand` → `CLFProcessRunner::run` | `src/CLFTools/CLFCommandToolHandler.cpp:43-102`；`src/CLFTools/CLFCommandExec.cpp:13-33`；`src/CLFCore/CLFConfigLoader.cpp:77-78` | 前台的风险分类（Command）、确认、cwd 边界、退出码白名单（grep/rg 等 1 算成功）、错误归一化和输出限额不能因 B 被破坏。 |
| `CLFProcessRunner::run` 是同步阻塞循环：Windows `CreateProcessW(CREATE_SUSPENDED|CREATE_NO_WINDOW)` → Job `KILL_ON_JOB_CLOSE` → 每 50ms 轮询等待并 Peek/Read 管道 → 取消/超时 `TerminateJobObject`；输出用 `OutputLimiter` 各 256KiB 头尾限额；POSIX 为未验证实现 | `src/CLFTypes/CLFProcessRunner.cpp:210-504`；`CLFProcessRunner.hpp:29-70` | 已有可复用的进程创建/Job 杀树/取消/限额语义，但没有“非阻塞启动+读线程/句柄+增量输出+外部取消 handle”的接口。直接 `std::thread([]{ run(); }).detach()` 无法安全取消/回收/报告退出、无法可靠把完成送到父级，也会破坏 Job 句柄生命周期；应抽出/扩展受控后台执行原语，而不是复制一份 shell 逻辑。 |
| `CLFAsyncSubmit` 一次只跑一个回合 worker（launch 先 join 上一个，`m_submitting` 一个原子）；没有 `setOnIdle`/完成回调 | `src/CLFTUI/CLFAsyncSubmit.hpp/.cpp` | 父回合执行在唯一 worker 上；后台线程不能直接碰 `m_output`/`m_context`/writer。唤醒需在回合结束之后由主线程安全调度；S0 尚没有 S4 的 `setOnIdle`，B 设计不能假定它已存在。 |
| Repl 退出路径 `screen.Loop` 返回后只 `asyncSubmit.join()` 再清 screen；busy checker 目前只查 `asyncSubmit.busy()` | `src/CLFTUI/CLFRepl.cpp:205-230,303-305,372-455` | 后台任务不属于 asyncSubmit 线程；`/exit`、异常退出、窗口关闭必须另加取消所有并等待/回收的顺序，否则会出现仍写父文件/仍跑子进程却被销毁。 |
| `CLFEventBus` 语义帧与 writer 的落库职责：回合事件由 AgentLoop 线程发布；`CLFSessionWriter` 只把语义帧落 jsonl；`CLFMessage` 刚在 S0 追加 `m_subtype/m_taskId`，`CLFTurnInput` 只有 `CLFSubagentNotice` 一种通知 | `src/CLFTypes/CLFEvents.hpp`；`src/CLFCore/CLFSessionWriter.cpp`；`src/CLFCore/CLFAgentLoop.hpp`（S0） | 后台完成通知不能由后台线程直接 publish 父总线（保持 subagent 设计“子线程零 publish”的纪律）；可复用 S0 的合成通知/落库路径，但类型、subtype 与 turn 行语义要由 B 设计定，不能把后台 shell 伪装成 `subagent-notice`。 |
| S0 已提供 `CLFTurnOutcome`、`requestInterrupt()` sticky、`TurnFailed`、notices 注入、`Interrupted.m_inputCommitted`、writer 状态修复；还没有 Manager/完成队列/唤醒 latch | commit `c083c4c`；`.dsh/plans/test/报告-subagent-S0验证.md` | 底座可使用这些稳定接口，不需要重改 S0 语义；S4 的 UI 唤醒接线的缺口仍在，B 只负责提供线程安全回调与可测试队列，不在此阶段顺手实现 S4。 |
| UI 设计已批准并要求：真正后台任务才注册为 BackgroundJob source；稳定 id、label/kind/startedAt、状态、endedAt/detail、可选 progress；只统计非终态；不重复统计子代理内部进程；重启/重连清旧运行态；完成通知由 B 定义并走同类 `BackgroundJobNotice` | `design/设计-UI界面信息显示优化.md:203-243` | B 的设计/测试须明确这些字段与计数规则，给未来 UI 适配器稳定来源；本批不实现 UI 条/`/tasks` 视图（UI 仍不插队）。 |
| 现有配置只有 `agent.command_default_timeout_sec`/`command_max_timeout_sec` 等；没有后台任务并发上限、结果保留、输出落盘、唤醒开关的 B 专属键 | `src/CLFCore/CLFConfigLoader.cpp`、`config/agent_settings.json` | 配置键/默认值由 B 设计给出且保持缺省安全（不改变旧配置行为）。 |

---

## 三、问题拆解与倾向（分析层，未冻结接口）

### 3.1 底座与消费者的边界

- 底座放 **`clf_core`**（纯 C++ 进程内结构，不依赖 `clf_tools`/插件/FTXUI；`clf_core` 已经依赖 `clf_types` 可用 `CLFProcessRunner`）。不放 `clf_types`：它现在是最底层纯数据/OS 原语，任务注册表/唤醒/取消编排带线程与回调，不宜再向 types 加业务状态机。也不放 `clftools`：subagent Manager 在 core，反过来让 core 依赖 tools 会破坏现有依赖方向。
- 共享的应是**任务生命周期与通知事实**：id/kind/label/status/时间/终态队列/wake/cancel/join/activeCount/hasPendingWork/waitForIdle。子代理的 child 装配、token、提示词、子会话落库与后台 shell 的进程组/输出限额/退出码语义属于消费者扩展，不塞进公共状态机。
- 每个消费者可提供自己的完成载荷（shell：exitCode、stdout/stderr 摘要、timedOut/cancelled；subagent：text、diagnostic、tokens、cancelSource）。公共取数队列至少要能携带稳定任务信息 + 消费者特有结果；具体 type-erased/派生/变体形式留给设计评审，不在分析里定死。
- 推荐设计显式区分 **dispatch/launch（只做校验+登记+启动）** 与 **worker 执行体（后台运行+写终态）**；终态 CAS 只允许一次；`takeCompletions` 只搬队列不 join；`reap/join` 在锁外；析构先停/取消再 join。subagent 设计 §4.1 的同款纪律对 shell 也适用。

### 3.2 后台 shell 的工具形态（需用户拍板）

| 方案 | 优点 | 问题/代价 |
|---|---|---|
| A 参数式：现有 `execute_command` 增 `run_in_background:true`（用户旧倾向） | 模型只需一个命令工具，概念连续；schema 可说明默认前台 | `execute_command` 在 `tools.command` DLL 内、ABI 是同步 `callTool`；要实现后台必须：①新增宿主侧异步任务服务并让插件跨边界调用（不能保存 ctx/cb；需要新接口或由宿主工具替换）；或②把 execute_command 迁回宿主内建，绕开插件边界。前者扩大 ABI/插件改动面，后者改变既有插件架构；还要处理同一工具调用两种完全不同的返回契约：前台返回输出 JSON，后台返回 jobId+receipt，模型容易误读。 |
| B 独立宿主管辖工具（例如 `run_command_background`；名称由设计定） | 新工具可直接挂在核心/宿主内建注册（像 CUA 六工具的宿主注册模式），**不触碰 plugin ABI**；结果契约单一（永远返回 jobId/状态，不返回最终 stdout）；前台 `execute_command` 零行为改动；描述可独立写清“不要轮询/何时用”；将来 subagent Manager 也不依赖它 | 模型多一个命令类工具（描述/触发引导需写清何时用后台而不是前台）；需要新的参数 schema、权限确认、输出/取消/通知入口；与前台工具共享执行原语而不是共享 handler。 |

**分析建议**：优先选 **B 独立宿主管辖工具**，现有 `execute_command` 与 `tools.command` 插件保持不变；把“后台启动”作为核心/宿主能力而不是插件回调能力，可同时满足 ABI 红线与同步契约。最终由用户在批准分析时选 A/B（或明确接受 A 的宿主内建改造）；未经拍板不设计成既改插件 ABI 又把两种契约混在一个 handler。

### 3.3 进程与输出模型（后台 shell 的核心难点）

1. **所有权和取消**：后台 shell 的工作线程（或受控 reader/waiter）负责持有进程/Job 句柄；外部只持任务取消句柄/旗标，不裸共享 HANDLE。Windows 继续用 Job Object `KILL_ON_JOB_CLOSE` 与树杀；正常完成/超时/取消/析构都要等进程退出并回收句柄。POSIX 沿用现有“未验证”标记，不在本批假装通过。
2. **超时语义**：前台命令默认 120s、上限 600s（用户给定命令可持续时长，后台 dev server 可能要长期跑）。设计要给出后台自己的运行上限/默认（例如后台默认不按 120s 强杀，另设可配置最长运行时间或 0=不限，必须显式取消/退出清理）；不能默默继承短 timeout 把合法后台任务杀掉，也不能让用户以为有上限其实没有。此项是设计决策，不在这里定默认数字。
3. **输出**：现有 `OutputLimiter` 头尾保留 + 错误归一化可复用/抽取；后台需要能读到任务结束时的 `<exitCode, stdout, stderr, timedOut/interrupted/truncated>` 摘要，同时不能无限内存。建议倾向：内存保留有界摘要用于通知/模型读取 + 可选落盘完整日志（路径/大小/隐私规则由设计定）；是否给模型提供“查看正在运行/已结束任务输出”的动作、是否向 UI 推流式输出，分析建议首版最多只给有界终态摘要 + 任务列表，不做每 100ms transcript 刷屏（符合 UI 设计“活动条只读/完成通知”）。
4. **退出码语义**：前台 handler 的 `exitCodeMeansSuccess`（grep/rg/findstr/diff/fc 返回 1 正常）是面向模型的成功判定；后台终态是否区分“进程正常退出但命令语义非零”要设计明确。至少不得把退出码 1 的 grep 一律报 Failed、也不能把非零退出谎报成功。`Completed` 建议表示进程已正常结束（有退出码），`Failed` 表示无法启动/运行故障/被判定失败；具体映射由设计钉死并测试。

### 3.4 完成通知、唤醒与 busy 丢失

- subagent 设计已给出可借鉴的统一结构：任务完成先入完成队列，由主线程 drain；自动唤醒开时合成空文本回合处理通知，关时排队到下次用户输入；busy/确认期不立即唤醒，靠 `wakePending` latch + `setOnIdle` + 50ms 定时器兜底，不能丢唤醒。B 底座至少提供“每个终态恰一次唤起尝试”的线程安全回调和可 drain 的队列；真正的 Repl 接入在 B2（后台 shell 需要它做产品闭环），S4 的 subagent UI 接入是后续复用同一通道。
- S0 的 `CLFTurnInput.m_notices` 当前元素类型叫 `CLFSubagentNotice`，subtype 是 `subagent-notice`。后台 shell 的通知不能复用该 subtype 冒充子代理；设计需在“追加通用通知类型/字段（保留 S0 旧字段与旧 subtype 兼容）”与“独立 BackgroundJobNotice 通路”之间定一个最小扩展，并同步 codec/writer/replayer/摘要标题跳过规则。UI 设计已把后台完成通知命名为 `BackgroundJobNotice` 方向，test plan 应覆盖。
- 唤醒回调只能由主线程消费；后台线程不直接访问父 `m_output`/`m_context`/`CLFSessionWriter`（subagent 设计“不变量 2：子线程零 publish 父总线”同样适用于 shell）。完成通知内容不含原始大段 stdout 的无限文本；截断/脱敏由设计定。

### 3.5 落盘、崩溃与恢复

- 仅内存注册表无法跨重启；进程崩溃后子进程可能随 Job/系统清理，也可能（POSIX 未验证）仍有残留可执行体。重启后**不能假装任务还 Running**。
- subagent 设计已有 `subagent_launch`/`subagent_finish` 写前 + turn 行交付事实的成熟口径；B 底座给消费者提供“**先落终态记录，再入队/唤醒**”的顺序钩子，不拥有子代理/后台 shell 的具体 jsonl 行格式。后台 shell 是否也写 `job_launch/job_finish`（或复用 session event_log/新行类型）及恢复时是否给模型 “上次后台任务运行期中断，结果不可信” 的提示，需 B 设计明确并纳入 test；`loadJsonl` 对未知行类型已静默跳过（既有行为），新行需检查 `CLFSessionManager`/Replayer 兼容。
- 交付/去重：子代理以 turn 行的 `taskId` 作为交付事实；后台任务对应的“已通知”事实若持久化，也应由 turn 行/明确记录推导，不造第三种中间标记产生“写了 delivered 没写 turn 行”的丢结果窗口。

### 3.6 生命周期与 UI/quiesce

- `/exit`：先停止接受新任务→取消全部后台任务并 join/等进程退出→再关会话/释放，不能只 `asyncSubmit.join()`；具体命令名/交互由设计定。
- `/clear`、`/resume`、插件 unload/reload：按 subagent 设计已定的矩阵类推——切会话时不能把旧任务的完成通知注入新会话；插件 quiesce 需要 `activeCount()>0` 的通用来源（底座第三条硬需求）。后台 shell 若启动后只依赖宿主进程原语、不再调用插件，则 unload 是否须等待可由设计说明；但底座 API 必须能报告活跃数。
- 用户 ESC 只停当前父回合，不应静默杀掉后台任务（与 D5 的语义一致）；`kill` 类的显式命令才取消任务。取消来源、终态如何记录、是否给模型发通知必须设计定（分析倾向：用户主动取消的 shell 不自动唤醒父级；系统/超时/失败则按终态通知策略）。
- 活动 UI 合同：B 的任务信息应可直接投影到 `BackgroundJob` source 的稳定字段；`kind` 区分“后台任务”与子代理，子代理内部工具进程不注册为额外 job（避免重复计数）。UI 条/`/tasks`/F2 属长期 UI 专题，不在 B 实现范围，但 B 不得把未来投影需要的字段设计死。

### 3.7 安全与资源边界

- 后台启动是 Command 风险操作，必须走与前台命令相同的安全策略/确认门；确认文案必须说明是后台执行；不允许因“先返回回执”绕过确认或绕过 cwd 边界。现有 `CLFToolExecutor` 对 Command 的风险判定/确认顺序需在设计中回指，不得把新工具默认标 Read。
- 确认是一次启动授权还是持续授权：启动后不因父回合结束而撤销；模式切换是否杀正在跑的后台任务建议“不追溯，只影响新任务”，需设计记录。取消/退出必须能强制终止树，不依赖被取消进程自愿退出。
- 资源：并发后台数上限、单任务输出上限、总内存/线程数量、完成任务保留时长/数量上限、日志文件清理都属于设计必须钉死的点；缺省配置需保守且不影响旧命令。
- 日志/通知不得把未截断的 stdout、API key、绝对用户路径以外的机密原样扩散；沿用现有输出限额/UTF-8 安全截断策略。

---

## 四、建议的 B 设计/测试必须回答的问题（验收维度草稿）

以下只作分析结论和后续 test 方案的候选维度，**不是已批准用例编号**：

1. **启动回执时延与不阻塞**：工厂/进程创建被延迟（可用注入 fake 起步）时，launch 仍快速返回合法 id；父回合并发继续；id 稳定、随机后缀不跨重启碰撞。
2. **生命周期状态机**：Running→Completed/Failed/Cancelled 仅一次；未知 id、重复终态、完成与取消竞争、取消后自然完成、构造期取消都有确定结果；完成队列不丢不重；`takeCompletions` 不等 worker join。
3. **线程/锁**：唤醒回调在任意后台线程调用且锁外执行；busy/确认期唤醒不丢（latch/onIdle/兜底至少设计写明责任边界）；析构无死锁；线程可回收；`activeCount/hasPendingWork/waitForIdle` 语义（含无任务立即返回、等待期间周期日志）。
4. **后台 shell 真进程**：真实子进程可跨父回合继续运行；启动回执立即返回；进程退出（0/非0）后得到正确终态/退出码；启动失败（不存在命令、权限）有 Failed 诊断；grep 退出码 1 等前台语义不被误判（若适用于后台）。
5. **取消/超时/退出**：真实长跑进程被取消时整棵进程树终止（包括孙进程）；超时路径同杀树；`/exit`/析构/切会话有界 join 无孤儿；取消后同一底座可继续派新任务；用户取消的终态/通知不被当成功。
6. **输出**：大量 stdout/stderr 限额、头尾保留、UTF-8/中文不劈半、截断标志；并发输出不竞态/不丢尾；不占满内存；通知/活动摘要的截断口径与展示脱敏。
7. **通知与唤醒**：完成自动唤醒一次、不打断确认条/busy；关自动唤醒排队到下次输入；空文本合成回合只注入通知不产生空 user；历史/resume 不重复、不显示成用户发言；后台通知与 subagent 通知互不串。
8. **持久化/崩溃顺序**：先落 finish 再入队/唤醒（可注入阻塞存储验证顺序）；崩溃只剩 launch 时恢复给人以“结果不可信”的提示；已交付不重复；旧文件无新字段仍可读。
9. **UI 合同**：只统计真实未终态后台任务；taskId/label/kind/startedAt/status/endedAt/detail 可映射；子代理内部进程不重复计；重启/重连清旧活动；终态后计数下降。
10. **兼容/安全/插件**：旧前台 `execute_command` 全部既有测试逐字通过；新后台工具的权限确认、cwd 边界、危险命令检测、取消通道不绕过；不修改 `CLFPluginApi` ABI；`tools.command` 卸载/重载在活跃任务/完成回调期间不崩不悬垂。
11. **无头/CI**：可无 TUI 驱动“启动→等待→通知→继续”或等价 `--prompt --record`/脚本入口；等待有界、退出码/状态可断言（与 subagent 的 S4b 设计协调，B 不抢占其接口）。
12. **默认与回归**：所有旧测试（当前 61/61）保持全绿；新增配置缺省不改变旧行为；build Debug / `--version` 冒烟。

---

## 五、影响面（候选，待设计收敛）

- 新增（名称待设计）：`src/CLFCore/CLFAsyncTask*.hpp/.cpp`（共享底座）、后台 shell 的 Manager/工具/输出模型（core 或 tools，按 3.2 拍板决定）；对应新测试 target `qa_CLFAsyncTask*` / `qa_CLFBackgroundShell*`。
- `src/CLFTypes/CLFProcessRunner.*`：抽取/扩展可后台持有的进程原语（启动返回可控 handle、异步读取/取消/Job 关停），或新增同层后台进程包装复用其实现；不复制两套杀树/限额逻辑。
- `src/CLFTools/CLFBuiltinTools.*`/`CLFTools/CMakeLists`：若选独立宿主工具；`src/CLFPlugins/Command/*` 与 `CLFPluginApi` 原则上不改；`CLFToolExecutor`/`CLFToolScheduler` 视需要接线（风险门/handler）。
- `src/CLFCore/CLFAgentLoop.*`、`CLFConfigLoader.*`、`CLFSessionWriter/Replayer`、`CLFTypes/CLFTypes.hpp`/`CLFEvents.hpp`、`src/main.cpp`、`CLFTUI/CLFRepl.*`、`CLFCommands.*`、`CLFInputHandler.*`、`CLFTerminalEventAdapter.*`：通知注入/唤醒、命令（列表/开关/取消）、退出清理、配置与帮助；严格遵守字段末尾追加、枚举末尾追加、不并行改共享。
- `config/agent_settings.json`/`config/README.md`/`README.md`/`CHANGELOG.md`：新键默认、使用说明；不写受版本控制文件里的密钥。
- 文档：本分析获批后依次写 `design/设计-共享异步任务底座与后台shell.md`、`test/测试-共享异步任务底座与后台shell.md`，三处文件名保持同一主题名；不修改 `.dsh/plans/**/archive/`。

---

## 六、决策记录（2026-12-16 已批准：用户“继续”＝接受以下建议）

| 编号 | 决策 | 选项/分析倾向 |
|---|---|---|
| D-B1 | 后台 shell 的工具形态 | **倾向 B：独立宿主管辖工具**（如 `run_command_background`，名称设计阶段定），现有 `execute_command` 与插件 ABI 零改动；若选 A 参数式，须接受把 `execute_command` 迁回宿主内建或新增宿主异步服务、并承担双结果契约。用户旧倾向参数式，请明确取舍。 |
| D-B2 | 是否接受“共享底座放 `clf_core`、只统一生命周期/通知/唤醒/取消/回收，不统一子代理和 shell 的业务结果” | 倾向接受；避免两个消费者各造状态机，也避免 core 反向依赖 tools/plugin。 |
| D-B3 | 后台 shell 运行上限/超时语义 | 倾向后台不自动继承前台 120s/600s 短超时，另设可配置运行上限（或 0=不限）且显式取消/退出必杀树；具体默认值设计阶段定并写清。 |
| D-B4 | 输出策略 | 倾向“有界内存摘要（头尾 UTF-8 安全截断，用于通知/读取）+ 可选完整日志文件（设计阶段定保留期与清理）”；首版不向 transcript 流式刷 stdout。 |
| D-B5 | 持久化/崩溃口径 | 倾向“底座提供终态先落盘再通知的顺序钩子；shell 也写 launch/finish 记录，重启后把未完成标为不可信/中断，不重新附着旧进程；已通知不重复”。具体行类型与恢复提示由设计定。 |
| D-B6 | 取消/退出语义 | 倾向沿用已批准的 subagent D5 精神：ESC 不杀后台任务；显式取消/切换/退出级联；用户主动取消不自动唤醒，异常/完成按通知策略。 |
| D-B7 | 并发/保留默认 | 倾向设计给出保守默认（上限小的并发数、完成后保留有限条数/时长，均可配置），不改变旧配置行为；具体数字由设计/测试评审。 |

**批准记录**：上表 D-B1～D-B7 均按“倾向”列作为已批准决策，设计文档据此展开；若用户后续修订，以显式变更记录回写。设计须单独获批后才写测试方案，测试方案获批后才进入实现；S1 继续等待 B1 落地。
