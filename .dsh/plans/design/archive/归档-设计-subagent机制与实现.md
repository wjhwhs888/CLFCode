状态：已批准

# 设计-subagent 机制与实现（第一批：spawn 型异步子代理）

- **状态**：设计稿 **v3**（2026-12-11 两轮独立审查后修订；补无头模式与 L2/L3 测试；审查记录见 §〇）；**已批准 2026-12-14**
- **测试报告**：`.dsh/plans/test/测试-subagent-触发场景.md`（A01-A08 自动化 + M01-M10 人工）
- **上游分析**：`分析/分析-subagent机制与实现要点.md`（807 行，2026-11-05；机制权威）
- **代码基线**：`0e4eebf`（v0.10.1 文档同步提交，工作区干净，ctest 46/46）
- **前置依赖**：共享异步任务底座（后台 shell 批，用户已定顺序「底座 → 后台 shell → subagent」）
- **第一批范围**：模型通过 `subagent` 工具派发一个**自包含、独立上下文**的子 agent；子 agent 异步运行，结论以合成消息回投父级并唤醒父级新回合；可取消、可见、可恢复。
- **不在本批**：`subagent_fork`（复制父历史）、子代理再派子代理（默认深度 1）、结构化 outputSchema、模型/preset 选择、跨进程子任务、后台 shell 本体。

---

## ⚠ 口径变更（相对分析文档与 v1 设计稿，2026-12-11）

| 议题 | 旧口径 | 本设计口径 | 依据 |
|---|---|---|---|
| 自动唤醒 | 分析 §3「终端 CLI 不做自动唤醒」 | **做**，默认开，命令可临时关；关闭时结果排队到下次用户输入 | 用户拍板；Claude Code 实证；dsh `sendWaking` |
| handler 不能等 | 分析 §7「绝对不能让 handler 等」（普适） | **限定为 CLFCode/dsh 调度器约束**（占槽位 + head-of-line + 无工具超时） | `CLFToolScheduler.hpp:8-13`、`CLFToolExecutor.hpp:106-108` |
| 子 agent 输出通道 | 分析 §7「独立输出通道」 | 子 agent **完全不设输出**（null 输出已是受支持模式：非交互模式即如此） | `main.cpp:149-156`、`CLFAgentLoop.cpp:69/99` 空守卫 |
| 结果交付 | v1「runTurn 返回值 + 字符串前缀」 | `CLFTurnOutcome` 结构化；默认 `stream=true` 下旧返回值恒为空（`:745`），不能用 | `config/agent_settings.json:16` |
| 父总线「单生产者」 | 文档与 v1 均称单生产者 | **现有代码已有第二个生产者**（ConfirmResponse 由适配器线程发、History 由 Replayer 线程发）；`m_nextSeq` 原子分配，无数据竞争但「全局 seq 严格保序」不是字面事实。本设计的硬约束改为：**子 agent 线程零 publish 父总线** | `CLFEventBus.hpp:6-9`、`CLFTerminalEventAdapter.cpp:184`、`CLFSessionReplayer.cpp:115` |
| 已送达判定 | v1 新增 `subagent_delivered` 行 + `markDelivered` | **删除第三种行**：turn 行里的通知消息本身就是交付事实（带 taskId），对账从文件推导 | 审查 R2-S3：不同线程/不同文件/顺序不可保证 |
| 错误回合落库 | v1 未处理 | 新增终态事件 `TurnFailed`；Error 回合也写 turn 行（无 assistant） | 审查 R1-S7 / R2-S1：现状 Error 回合整轮不落库，且 writer 状态泄漏污染下一轮 |
| 非交互模式 | v2 初稿「不创建 manager、不注册工具」 | **创建 manager、注册工具**；新增 `--record` 落会话；回合后 drain 子任务并继续（headless） | 测试与脚本化的唯一自动化入口；见 §4.9、测试报告 L2 |
| 触发引导 | v2「只靠工具描述」 | **双落点**：工具描述 + 系统提示词「子代理」段 | L0 实证：只靠描述 0/3 触发；加系统提示词后 2/2（测试报告 §3.1） |

---

## 〇、审查门（实施前必填）

> 规则（`~/.claude/CLAUDE.md` 第 41-48 行）：实施前完成审查；每条结论可追到代码/文档证据。

### 0.1 审查记录

| 轮次 | 角度 | 结论 | 处置 |
|---|---|---|---|
| R1 | 架构/线程/生命周期（对照源码） | **需修订后实施**：唤醒悬垂捕获/丢唤醒、交付缺少 taskId+父文件、线程回收策略未定义、插件热卸载与子 agent 无互斥、sticky 取消窗口、`/resume` 先取消不等待导致误报孤儿、Error 无终态、`Cancelled` 被空文本覆盖 | 全部采纳，v2 逐条修订（见 0.2） |
| R2 | 协议/落库/唤醒/UX（对照源码） | **需修订后实施**：Error/中断回合与 writer 提交点分叉、busy 吞唤醒、`delivered` 与 turn 行解耦、`m_pending` 跨线程、`/clear` 污染、摘要期中断写错 turn 行、空文本 assistant 不一致、摘要/标题把通知当用户话 | 全部采纳，v2 逐条修订（见 0.2） |
| R3 | 自审：失败矩阵 × 真实场景 + 编号/交叉引用 | 见 0.3 | — |

### 0.2 审查发现与修订对照（必须项）

| # | 审查发现 | v2 落点 |
|---|---|---|
| A1 | 唤醒闭包 `[&]` 捕获栈上 `input` → 悬垂 | §4.3：值捕获 + `submitTurn(CLFTurnInput)` 按值 |
| A2 | busy 期间唯一 wake Custom 被吞，之后无事件源 → 永不唤醒 | §4.3：`wakePending` latch + `CLFAsyncSubmit::setOnIdle` + 50ms 既有定时器兜底 |
| A3 | `wakeCallback` 与 Repl 析构竞态 | §3.3/§4.8：回调加锁拷贝；`run()` 退出前清空 |
| A4 | 通知缺 taskId/父文件，resume 后无法对账、每次重复注入 | §3.6/§4.5：`CLFSubagentNotice{taskId,text}`；turn 行即交付事实，删除 delivered 行 |
| A5 | `takeCompletions` 内 join → UI 冻结/互锁 | §4.1：`m_done` 判据 + 锁外 `reap()`；`takeCompletions` 不 join |
| A6 | 插件热卸载可能与运行中子 agent 并发 | §4.6：quiesce 条件加 `activeCount()>0` |
| A7 | sticky 取消在 `prepareTurn` 重置窗口丢失 | §4.4：`requestInterrupt` 置位顺序 + `prepareTurn` 先清后 exchange；E7 改为“不进 prepareTurn/不建文件” |
| A8 | `/resume` cancelAll 不等待 → 误报孤儿 + `copyLines` 撕裂 | §4.4/§4.6：切会话前 `cancelAllAndJoin()`；`copyLines` 复用追加锁 |
| A9 | Error 回合无终态事件 → 不落库 + writer 状态泄漏 | §3.6/§3.1：`TurnFailed` 事件；writer `TurnStarted` 无条件清状态 |
| A10 | `Cancelled` 被“空文本→Failed”覆盖 | §4.1：只在 `Completed` 时做空文本降级 |
| A11 | writer 在“空 user + 空 assistant”时整行不写 → 通知丢失 | §3.6：`writeTurnLine` 以 notices/tools 判定是否写 |
| A12 | 摘要期中断：TurnStarted 已发但消息未入上下文 → 文件多一条 | §3.6：`Interrupted.m_inputCommitted`；writer 未提交则不写 |
| A13 | Repl 改 outcome 后流式重复打印 / 错误文案丢失 | §3.1/§七 S0：打印规则逐条钉死 |
| A14 | `setOutput(nullptr)` 只加 return 会留悬垂回调 | §4.2 第 5 条：先解绑旧 output 再判空 |
| A15 | `ChildFactory` 返回具体 AgentLoop → H1-H13 无法用桩 | §3.3：`ICLFSubagentChild` 接口 + fake child |
| A16 | `launch` 内同步构造 child（3 个 git 子进程 + 全量 prompt）→ 回执慢 | §4.1：child 构造移入子线程；launch 只准入+落库+起线程 |
| A17 | `main` 工厂自引用写法编译不过 | §4.7：`manager` 指针延迟绑定 |
| A18 | taskId 进程重启后重复 → 与旧记录混淆 | §3.2：taskId 用随机后缀，不依赖进程内序号 |
| A19 | `m_pending` 跨线程读写 UB | §4.3：`m_noticesMutex` 保护 pending/inflight |
| A20 | `/clear`/`/resume` 不清 pending → 旧结果注入新会话 | §4.6：切会话前清 pending + 丢弃未取完成项 |
| A21 | `/exit` 先清 active file → finish 行无处写 | §4.6：先 cancel+join，再清文件 |
| A22 | 空 assistant 进上下文但文件没有（包含链破坏） | §3.1：`finishTurn` 空文本不再 addMessage |
| A23 | 摘要/标题把通知当用户发言 | §4.6：summarizer/title 跳过 notice 消息 |
| A24 | 线程数估算偏低 | §4.8：计入 50ms 定时器与调度器线程 |
| A25 | brief 未落实“父级切分写范围” | §3.4 工具描述 + §4.2 brief 增一条 |
| A26 | 非交互/CI 无法跑 subagent（无 wake 循环、无会话文件）→ 无法自动化测试 | §4.9 无头模式：非交互注册工具 + `--record` + 回合后 drain；L2 A01-A08 |

### 0.3 自检结论

- 编号连续：§一~§十、A1-A26、D1-D9、S0-S9、H1-H13 / E1-E9 / P1-P9 全部可解析；L2/L3 场景编号在测试报告（A01-A08 / M01-M10）。
- 交叉引用：所有「见 §x」均存在；代码引用带文件:行。
- 术语一致：子 agent / 子会话 / 通知 / 唤醒 / 派发 五词不混用。
- 审查结论：**修订后方向成立，可进入 S0**（S1 需底座落地）。

---

## 一、目标与验收

### 1.1 验收标准

1. 模型调用 `subagent({"description":"reviewer","prompt":"..."})` → 工具**不阻塞派发线程**（launch 只做准入 + 落库 + 起线程；child 装配在子线程），父回合可继续或结束。
2. 子 agent 在独立上下文、独立 HTTP 客户端、独立事件总线、独立会话文件中运行；父上下文里**只有**一条结论通知。
3. 子 agent 完成后：
   - 默认（自动唤醒开）：父级空闲时自动开新回合处理通知；模型能看到结论并继续决策。
   - 自动唤醒关：界面立即显示完成通知，结果排队；下次用户输入时随该回合注入。
4. 子 agent 失败/被取消：父级收到带 `status` 与诊断的通知；失败不中断父回合。
5. `/subagent` 可查看运行中任务、开关自动唤醒、按 id 或全部取消。
6. `/clear`、`/resume`、`/exit` 不留未 join 线程；退出后无孤儿进程；插件卸载不与子 agent 并发。
7. 落库：通知以 `user` + `subtype="subagent-notice"` + `taskId` 进 turn 行；resume 回放渲染为通知行，不显示成用户发言。
8. 崩溃可见：强杀后 resume 能提示「子任务 X 运行期中断，结果不可信」；已交付的通知**不重复注入**。
9. 深度默认 1（子 agent 工具集无 `subagent`）；并发上限默认 2。
10. 无 subagent 调用时行为逐字不变（既有 46 测试全绿；Repl 打印规则不变，见 §3.1）。
11. **无头闭环**：`--prompt --record` 能完成「派发 → 等待 → 通知 → 继续」全流程并落库，供脚本/CI 断言（§4.9）。

### 1.2 边界（不归本批）

- 子 agent 之间/父子之间的写冲突检测与合并（运行时不做；父级派发时切分范围）。
- 子 agent 向用户提问（无交互通道；确认一律拒绝）。
- 子 agent 结果自动验证/打分、结构化 outputSchema。
- **图片**：子任务结果是**文本 only**（与 dsh settlement 一致）；父→子只传路径（子自己 `read_file` 重读）；
  子→父不返回图片对象（多模态二期再议）。见 §十一。
- 后台 shell（`run_in_background`）——独立批次，先于本批落地。
- 跨进程子任务、跨会话恢复运行中的子任务。

### 1.3 决策状态

| # | 议题 | 状态 | 结论/建议 |
|---|---|---|---|
| D1 | 自动唤醒默认开、命令可关 | **【已定】**（用户 2026-11-05） | 默认 `true`；`/subagent off` 临时关闭；关闭后结果排队到下次输入 |
| D2 | 先底座后 subagent | **【已定】**（用户 2026-11-05） | 本批以底座已落地为前提；见 §十 |
| D3 | 工具形态 | **【已决】**（2026-12-14） | `subagent` 独立工具（非把参数塞进命令工具） |
| D4 | 子 agent 模型 | **【已决】**（2026-12-14） | 同父模型；配置键 `subagent_model` 留空=同父（不实现切换） |
| D5 | ESC 是否级联杀子 agent | **【已决】**（2026-12-14） | **不杀**（后台语义）；`/subagent kill`、`/clear`、`/resume`、`/exit` 才级联 |
| D6 | 子 agent 用量是否并入父会话 | **【已决】**（2026-12-14） | 不并入父 `m_totalTokensUsed`（避免污染 turnTokens/摘要阈值），只在 `/subagent` 与日志显示 |
| D7 | 子会话保留期 | **【已决】**（2026-12-14） | 随主会话：主文件被 `cleanupOld` 删除时连带删除 `subagents/<stem>/`（M2） |
| D8 | 确认策略 | **【已决】**（2026-12-14） | 子 agent 的 confirm 回调恒为「拒绝 + 日志」；不升级给父级 UI（避免跨线程发 ConfirmRequested） |
| D9 | 无头模式与 `--record` | **【已决】**（2026-12-14） | 非交互注册 subagent 工具 + `--record` 落会话 + 回合后 drain（§4.9）；L2 自动化前置 |

> D3-D9 已于 2026-12-14 按建议批准；有异议在实施前回写本表。

---

## 二、方案总览

```
父回合（AgentLoop 工作线程）
  │  模型发起 tool_call: subagent({description, prompt})
  ▼
CLFToolScheduler 并发段（executor.run）
  │  handler = CLFSubagentToolHandler → manager.launch(name, brief, turnId)
  │     ├─ 准入（并发上限 / brief 校验）→ taskId（随机后缀）
  │     ├─ 写 subagent_launch 行到父会话文件（write-ahead，父文件快照）
  │     └─ 起 child 线程 → 立即返回 {"success":true,"content":"started subagent reviewer (sub-3f7a1c09)"}
  ▼
父回合继续/结束（不等待）
  │
  │            ┌──────────────── 子线程（每个子 agent 一条）────────────────┐
  │            │ factory(spec) → CLFSubagentChild（clf_tools 装配）          │
  │            │   CLFAgentLoop（独立 config/http/output=null）              │
  │            │   + 独立 CLFEventBus → 独立 CLFSessionWriter               │
  │            │   + 独立会话文件 history/subagents/<parentStem>/<taskId>/  │
  │            │   + 安全模式=父级当前 / confirm=恒拒绝 / 无 todo / 无摘要   │
  │            │ run() → runTurnEx({brief})                                 │
  │            └───────────────┬────────────────────────────────────────────┘
  │                            │ 终态：status + text + tokens
  │                            ▼
  │            manager：写 subagent_finish 行 → 完成入队 → wakeCallback()
  │                                         （只做 requestRefresh → PostEvent）
  ▼
UI 主线程（FTXUI 事件）
  ├─ 50ms 定时器 / onIdle / Custom：若 wakePending 且 !busy && !confirm → pollWake
  ├─ takeCompletions() → 通知行（⤷ 子任务 xxx 完成）
  ├─ autoWake 开 → 组装 notices → 值捕获 → 新回合（text 空，只有 notice）
  └─ autoWake 关 → 留 pending；下次用户提交时随 CLFTurnInput.notices 注入
```

**关键不变量**

1. 结果**不从 handler 返回值来**，从完成队列来。
2. 子 agent 线程**零 publish 父总线、零写父 context、零调父 output**；唯一跨线程动作是 `wakeCallback`（只做 `requestRefresh`）。
3. **turn 行是交付事实**：通知消息带 `taskId`，resume 对账从文件推导，不依赖内存/额外标记行。
4. 落库先于/等于上下文：通知入上下文与进 turn 行由同一 `TurnStarted` 事件驱动；未提交回合（摘要期中断）不写 turn 行。
5. 子 agent 线程不碰 UI/父级共享可变状态；共享的只有 manager 的锁保护队列与 appendLine 的静态锁。

---

## 三、数据结构与接口

### 3.1 `CLFTurnInput` / `CLFTurnOutcome`（`CLFCore/CLFAgentLoop.hpp`）

```cpp
// 合成通知（与 CLFTodoItem 同层，CLFTypes.hpp；taskId 用于 resume 对账）
struct CLFSubagentNotice {
    std::string m_taskId;   // "sub-3f7a1c09"
    std::string m_text;     // 通知全文（已按 subagent_result_max_chars 截断）
};

struct CLFTurnInput {
    std::string                        m_text;     // 用户输入（合成回合可为空）
    std::vector<CLFSubagentNotice>     m_notices;  // 在 m_text 之前注入（subtype=subagent-notice）
};

struct CLFTurnOutcome {
    enum class Status { Completed, CapReached, Interrupted, Error };
    Status      m_status = Status::Completed;
    std::string m_text;            // assistant 最终全文（流式/同步都有值）
    std::string m_error;           // Error 诊断
    bool        m_inputCommitted = false;  // 用户/通知消息是否已进入 context
};

CLFTurnOutcome runTurnEx(const CLFTurnInput& input);
std::string    runTurn(const std::string& userInput);  // 兼容壳：行为逐字保持
```

**`runTurn` 现状 → `runTurnEx` 映射（逐返回点，`CLFAgentLoop.cpp`）**

| 行 | 现状返回 | `runTurnEx` 映射 |
|---|---|---|
| 140 | `prepareTurn` false → `"[Interrupted]"` | `Interrupted`，`m_inputCommitted=false` |
| **158** | `m_interrupted → abortTurn()`（v1 漏项） | `Interrupted` |
| 164 | `ReturnError` → `"[Error] " + err` | `Error`，`m_error = err` |
| 166 | `ReturnInterrupted` | `Interrupted` |
| 192 | 工具段中断 | `Interrupted` |
| 204 | `finishTurn` | `Completed`，text = finalContent |
| 210 | 异常重试耗尽 | `Error`，`m_error = "Exception: ..."` |
| 226 | `concluded` 收尾 | `Completed` |
| 231 | `runWrapUp` | 由 `runWrapUp` 返回的 outcome 决定（`CapReached` / `Interrupted`） |

- `m_inputCommitted`：`Completed/CapReached/Error` 恒 `true`（错误发生在 prepareTurn 之后）；`Interrupted` 由 `m_turnInputCommitted` 决定（摘要期中断 = false）。
- `finishTurn` 改为**总是返回 finalContent**（流式也返回）；`runTurn` 兼容壳按 `m_config.m_stream ? "" : text` 还原旧行为。
- `runWrapUp` 改为返回 `CLFTurnOutcome`（内部 `:364 abortTurn` → Interrupted；`:368 requestWrapUpBody false` → Interrupted；`:390` 成功 → CapReached + text）。**禁止再用字符串 `"[Interrupted]"` 表达控制流。**
- `prepareTurn` 增参 `const CLFTurnInput&`：先逐条 `addMessage("user", n.m_text, "subagent-notice", n.m_taskId)`，再**仅当 `!input.m_text.empty()` 时** `addMessage("user", input.m_text)`（空文本合成回合不产生空 user 消息——否则上下文有、文件无）；`m_turnInputCommitted = true` 紧接其后（供 `emitInterrupted` 读取）。

**Repl 打印规则（S0 验收，替代 `response != "[Interrupted]"`）**

| outcome | 打印 |
|---|---|
| `Completed` / `CapReached` 且 `m_config.m_stream==false` | 打印 `m_text` |
| `Completed` / `CapReached` 且 `m_stream==true` | **不打印**（内容已由事件流渲染） |
| `Error` | 一律打印 `"[Error] " + m_error`（流式/同步都打印，保持现状） |
| `Interrupted` | 不打印 |

**空文本规则**：`finishTurn` 在 `finalContent.empty()` 时**不** `addMessage("assistant", "")`（避免“上下文有、文件无”；writer 本就跳过空 assistant）。

### 3.2 `CLFSubagentTaskInfo` / `CLFSubagentCompletion`

```cpp
enum class CLFSubagentStatus { Running, Completed, Failed, Cancelled };

struct CLFSubagentTaskInfo {
    std::string m_taskId;      // "sub-" + 8 位随机 hex（跨进程不冲突；显示用 name）
    std::string m_name;        // 模型给的 description（净化后 ≤ 40 字符）
    CLFSubagentStatus m_status = CLFSubagentStatus::Running;
    int         m_depth = 1;
    long long   m_tokens = 0;  // 完成时缓存（绝不读运行中 child）
    std::chrono::steady_clock::time_point m_startedAt;
};

struct CLFSubagentCompletion {
    CLFSubagentTaskInfo m_info;
    std::string m_text;        // 最终回答（截断后）
    std::string m_diagnostic;  // Failed 原因；Completed 为空
    long long   m_durationMs = 0;
    std::string m_cancelSource; // "" / "kill" / "clear" / "resume" / "exit"
};
```

### 3.3 `ICLFSubagentChild` + `CLFSubagentManager`（`CLFCore`）

```cpp
// 子 agent 抽象（测试用 fake，真装配在 clf_tools）
struct CLFSubagentSpec {
    CLFAgentConfig m_config;       // 已覆盖 stream=false / contextCompression=false
    std::string m_historyDir;      // 子会话根目录（manager 已拼好父 stem）
    std::string m_name;
    std::string m_brief;           // 已追加输出契约
    std::string m_securityMode;    // 父级当前模式（字符串）
    bool        m_visionEnabled = false;  // 父级运行时 /vision 开关（多模态；见 §十一）
    bool        m_allowSubagent = false;
    int         m_depth = 1;
};

class ICLFSubagentChild {
public:
    virtual ~ICLFSubagentChild() = default;
    // 构造时完成装配（会话文件已建）；run 跑单回合
    virtual CLFTurnOutcome run() = 0;
    virtual void requestInterrupt() = 0;
    virtual long long totalTokens() const = 0;
};

class CLFSubagentManager {
public:
    using ChildFactory = std::function<std::unique_ptr<ICLFSubagentChild>(
        const CLFSubagentSpec&)>;   // 在子线程内调用（允许慢：git/prompt）

    CLFSubagentManager(const CLFAgentConfig& parentConfig, ChildFactory factory);
    ~CLFSubagentManager();          // cancelAll + join（锁外）

    // 装配
    void setParentSessionFileGetter(std::function<std::string()> getter);
    void setParentSecurityModeGetter(std::function<std::string()> getter);
    void setWakeCallback(std::function<void()> callback);   // 加锁拷贝；空=不唤醒

    // 派发（工具 handler 线程）：只做准入 + launch 行 + 起线程
    bool launch(const std::string& name, const std::string& brief,
                const std::string& turnId, std::string& outTaskId, std::string& outError);

    // 前端（UI 主线程）
    std::vector<CLFSubagentCompletion> takeCompletions();   // 只搬队列，不 join
    std::vector<CLFSubagentTaskInfo>   listTasks() const;
    bool cancel(const std::string& taskId, const char* source = "kill");
    void cancelAll(const char* source = "kill");
    void cancelAllAndJoin();            // /resume、/exit 用（有界等待）
    void setAutoWake(bool on);
    bool autoWake() const;              // atomic
    int  activeCount() const;
    long long totalChildTokens() const; // 只读缓存值

    // resume 对账：返回孤儿/未送达通知（带 taskId）
    std::vector<CLFSubagentNotice> reconcileSession(const std::string& sessionFile);

private:
    struct Task;   // child / 线程 / m_done / CAS 状态 / 父文件快照
    void reapFinished();   // 锁外 join m_done==true 的线程
};
```

**线程纪律**

- `launch` 由 scheduler 并发段调用：全部状态在 `m_mutex` 内；`factory` **不**在锁内调用（在子线程内调用）。
- `takeCompletions/listTasks/cancel/mark*` 加锁；`cancelAllAndJoin` 先快照再锁外 join。
- `wakeCallback` 读取时在锁内拷贝 `std::function`；调用在锁外。
- `reapFinished` 只在 `launch` 入口与析构调用，**绝不持锁 join**。
- 析构：置停止标志 → cancelAll("exit") → 锁外 join 全部。

### 3.4 工具定义（模型可见）

```json
{
  "name": "subagent",
  "description": "把一个自包含的子任务派给独立上下文的子代理，异步执行，结果稍后以消息形式返回。子代理看不到当前对话，prompt 必须自包含。本工具不等待结果：派发后请结束本轮或继续其他工作。任务书里请写清允许改动的文件范围；同一文件不要同时派给两个子代理。一次最多同时运行 2 个（超出会被拒绝）。适用于需要读大量内容、只需结论的探索/审查；一条命令能出结果、或需要用户确认的事不要派。",
  "parameters": {
    "type": "object",
    "properties": {
      "description": {"type": "string", "description": "3-5 个词的短名，用于任务列表与通知"},
      "prompt":      {"type": "string", "description": "自包含任务书：目标、范围（允许改哪些文件）、约束、期望产出"}
    },
    "required": ["description", "prompt"]
  }
}
```

- `m_risk = Read`；`m_isConcurrencySafe = [](const std::string&){ return true; }`；**不声明** `m_concludesTurn`。
- handler 返回：成功 `{"success":true,"content":"started subagent reviewer (sub-3f7a1c09)"}`；拒绝 `{"success":false,"error":"..."}`。
- `success:false` 触发 scheduler 失败静默（同批剩余 `[skipped]`，`CLFToolScheduler.hpp:18-20`）——由工具描述“最多 2 个”降低触发概率；保留 fail-fast 语义（不引入软失败通道，M1 观察）。

**触发引导双落点（L0 预演实证，2026-12-11）**

L0 实测（`测试-subagent-触发场景.md` §3.1）：只靠本工具描述，“审查三个文件”场景 **3/3 不派**（模型自己读完）；
强化描述后能派但**先自读 5 个文件**；系统提示词加一段后 **2/2 早派**且通知/汇总正确。因此：

1. 工具描述保持上述文本（模型可见的“不该派”边界）。
2. `config/system_prompt_template.md` 增补以下段落（触发引导的**主落点**）：

```
## 子代理
- 需要通读 3 个以上文件 / 大段代码、而你只需要结论时，用 subagent 派发；
- 只需读 1-2 个文件或查一个事实时自己做，不要派；
- 派发后不要等待、不要轮询：结束本轮或继续别的工作，结果会以通知形式回来。
- 派发前最多先看 1-2 个文件确认范围，不要先把要交给子代理的内容自己读完。
```

3. 第 4 条为**建议追加**（针对“先读 5 个文件再派”的观察，尚未单独 A/B 验证）；前 3 条已由 L0 验证。
4. 自定义模板缺少该段时仍可工作（工具描述兜底），但主动触发率下降——升级/合并配置时必须保留该段。

### 3.5 配置键（`agent` 段，`CLFConfigLoader`）

| 键 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `subagent_max_active` | int | 2 | 同时存活上限（1-4 钳制）；与工具并发上限独立 |
| `subagent_max_depth` | int | 1 | 1 = 禁止孙代理 |
| `subagent_auto_wake` | bool | true | 初始自动唤醒开关 |
| `subagent_result_max_chars` | int | 4000 | 结果截断（UTF-8 安全，头 60% + 尾 40%） |

### 3.6 协议与落库增量

**(a) `CLFMessage` 追加两个字段（**必须追加在末尾**——`CLFContext.cpp:14` 是聚合初始化 `{role, content}`，插中间会静默错位）**

```cpp
struct CLFMessage {
    // ...既有 5 个字段...
    std::string m_subtype;   // "" | "subagent-notice"
    std::string m_taskId;    // notice 对应的子任务 id
};
```

- 请求序列化（`CLFProtocolAdapter`）忽略这两个字段（API 看到普通 user 消息）。
- 编解码落在**共享 helper** `messagesToJson/messagesFromJson`（`CLFMessageCodec.cpp:15-68`）——turn 行与 `.json` 归档两条路径一致。
- 老文件无字段 → 空，零破坏。

**(b) `CLFAgentEvent` 增量（枚举追加 + 字段追加）**

```cpp
enum class CLFEventType : uint8_t {
    // ...既有 23 个...（枚举值不可重排）
    TurnFailed,    // 回合终态：错误结束（payload: turnId / m_errorText）
};

struct CLFAgentEvent {
    // ...
    std::vector<CLFSubagentNotice> m_notices;  // TurnStarted：本回合注入的合成消息
    std::string m_origin;                      // HistoryUser："subagent-notice" / ""
    bool        m_inputCommitted{true};        // Interrupted：消息是否已进上下文
    std::string m_errorText;                   // TurnFailed：错误诊断（落库/日志）
};
```

- 不发 subagent 生命周期事件；子 agent 线程零 publish 父总线。
- `TurnFailed` 由 `runTurnEx` 的 Error 路径发射；适配器只 `stopStatusTimer()`（状态点已由 `StatusChanged(Error)` 渲染）；writer 写 turn 行（`withAssistant=false`）。

**(c) jsonl 新行类型（只用两种）**

```json
{"type":"subagent_launch","ts":"...","taskId":"sub-3f7a1c09","name":"reviewer","brief":"<≤200字>","turnId":"turn-12","depth":1}
{"type":"subagent_finish","ts":"...","taskId":"sub-3f7a1c09","name":"reviewer","status":"completed|failed|cancelled","text":"<≤4000字>","tokens":1234,"durationMs":41000,"cancelSource":"exit|kill|clear|resume|"}
```

- **交付不写第三行**：turn 行中的通知消息带 `taskId`，`delivered` 由扫描 turn 行推导（审查 R2-S3）。
- turn 行消息新增可选字段 `"subtype"` / `"taskId"`（仅非空时写）。
- `loadJsonl` 未知类型静默跳过（`CLFSessionManager.cpp:544`）；`scanSubagentRecords` 独立扫描（launch/finish/turn 三类都读）。
- 同一 taskId 的 finish **至多一条**：`Task::m_finishWritten` CAS 先到先写。
- 新增 `CLFSessionManager::appendSubagentLaunch/Finish`（复用 `appendLine`，tag 用新行类型）。

**(d) writer 状态机（根修，两处）**

1. `TurnStarted`：**无条件**清 `m_userInput / m_notices / m_toolEvents`（现状只覆盖 `m_userInput`，Error 回合后残留污染下一轮，`CLFSessionWriter.cpp:90-93/192-195`）。
2. `writeTurnLine`：
   - `Interrupted && !m_inputCommitted` → **不写**（摘要期中断，消息从未进上下文）；
   - 消息集合 = notices + user + [assistant] + tools；**notices 非空即写**（即使 user/assistant 为空）；
   - `TurnFailed` → `withAssistant=false`。

### 3.7 子会话文件布局

```
doc/contextHistory/
├── 2026-12-11_10-00-00_标题.jsonl
└── subagents/
    └── 2026-12-11_10-00-00_标题/          # 父会话 stem
        └── sub-3f7a1c09/                  # 每任务独立目录
            └── 2026-12-11_10-05-11_subagent-reviewer.jsonl
```

- 父会话无文件（理论上不会；非交互不注册本工具）→ `subagents/_unsaved/<taskId>/`，launch 行记 warn 不落。
- `cleanupOld`/归档只扫主目录，子目录默认保留（D7：M2 加连带清理）。
- 子会话文件只供事后追溯，resume **不读**。

---

## 四、详细设计

### 4.1 派发、准入与回收（`manager.launch`）

**launch（工具 handler 线程，必须快）**

1. 校验：`name` 净化（去控制字符、≤40 字符、UTF-8 安全截断）；`brief` 非空、≤32KB。
2. 准入：`activeCount >= maxActive` → 拒绝；`depth >= maxDepth` → 拒绝（正常不可达）。
3. `taskId = "sub-" + 8hex`；`parentFile = parentFileGetter()`；`parentMode = parentSecurityModeGetter()`。
4. **write-ahead**：`subagent_launch` 行（`appendLine` 静态锁，跨线程安全）。
5. 建 `shared_ptr<Task>`（状态 Running，`m_finishWritten=false`，`m_cancelSource=""`），登记 registry。
6. 起线程：`[task, this]{ runChild(task); }`（**不 detach**）。**不构造 child**——构造在子线程内。
7. 返回 taskId；handler 拼回执。

**runChild（子线程）**

```cpp
try {
    if (task->cancelled()) { finishWrite(Cancelled, "", 0, src); return; }  // 起线程前被取消（atomic 判据）
    auto child = m_factory(spec);        // 慢操作（git/prompt/建会话文件）在此
    task->m_child = std::move(child);
    if (task->cancelled()) task->m_child->requestInterrupt();   // sticky 位生效
    auto outcome = task->m_child->run();
    // 取消优先：CAS 失败说明 cancel() 已定终态
    status = task->cancelled()                 ? Cancelled
           : (outcome.m_status == Error)       ? Failed
           : (outcome.m_status == Interrupted) ? Cancelled
           : Completed;
    text = outcome.m_text;
    if (status == Completed && text.empty()) { status = Failed; diag = "子任务未产生最终回答"; }
    if (status == Failed) diag = outcome.m_error.empty() ? "未知错误" : outcome.m_error;
    if (status == Cancelled) diag = "已取消(" + cancelSourceName() + ")";
    tokens = task->m_child->totalTokens();   // 完成后才读
    if (finishWrite(status, text, tokens, diag) && status != Cancelled) { enqueue(completion); wake(); }
} catch (const std::exception& e) {
    if (finishWrite(Failed, "", 0, e.what())) { enqueue(completion); wake(); }
} 
task->m_done = true;   // 最后一步；m_finishWritten 保证只写一条
```

- `m_cancelSource` 用 `std::atomic<int>`（None/Kill/Clear/Resume/Exit），避免跨线程读 `std::string` 的竞态；写 finish 时再映射成字符串。
- `finishWrite` 内部 `m_finishWritten.exchange(true)` 守卫：返回 false = 已有终态（取消先到），不再入队/唤醒。

- **装配失败**：异常路径写 `finish(failed)`（不产生假孤儿）；`appendLine` 失败仅 warn。active 计数在 Task 移出 registry（reap/完成回收）时减，**不依赖 finish 是否写成功**。
- **线程回收**：`runChild` 末尾 `m_done=true`；`reapFinished()` 在 `launch` 入口与析构调用，锁外 `join` 已完成的线程；`takeCompletions` **不 join**。活跃计数 = registry 中非终态 Task 数（由 CAS 状态与 `m_done` 共同决定）。
- **取消竞态**：`cancel()` 用 `compare_exchange` 把 Running→Cancelled 并记录 source；`runChild` 只在 CAS 成功时写完成态。取消在 child 构造期间到达 → `m_cancelSource` 已置位，构造完后立即 `requestInterrupt()`（sticky 位生效，见 §4.4）。
- **finish 写出**：`m_finishWritten.exchange(true)` 成功才写；写 launch 时捕获的 `parentFile`（不是当前 active file）。

### 4.2 子 agent 装配（`clf_tools/CLFSubagentChild`，11 条）

| # | 动作 | 原因/缺口 |
|---|---|---|
| 1 | `cfg = spec.m_config`（manager 已设 `stream=false`、`contextCompression=false`） | 无 UI 不需要流式；子会话短命，避免摘要再发 LLM |
| 2 | `CLFAgentLoop loop(cfg, nullptr, {}, fileService)` | 独立 HTTP 客户端（`abort()` 实例级，`ICLFHttpClient.hpp:36`） |
| 3 | 注册工具：builtin + plugin；`spec.m_allowSubagent==false` 时不注册 `subagent` | 深度裁剪；工具注册必然按实例（handler 捕获各自 agent） |
| 4 | `loop.setSecurityMode(CLFSecurityPolicy::modeFromString(spec.m_securityMode))` | **缺口 9**：构造只读 `config.m_securityMode` 初值（`:56`） |
| 5 | `loop.setConfirmCallback(deny)`：`{ log("[Subagent] confirm denied: "+p); return false; }` | **缺口 5/9**：空回调 = fail-open（`CLFToolExecutor.cpp:569/603`） |
| 6 | 不调用 `loop.setOutput`；顺手把 `setOutput` 改为**先解绑旧 output** 再判空（`if (m_output) m_output->onInterrupt(nullptr); m_output=output; if(!output) return;`） | 子 agent 无 UI；防止旧回调悬垂（审查 A14） |
| 7 | 独立 `CLFEventBus bus` + `CLFSessionWriter writer(&bus, [&loop]{ return loop.getActiveSessionFile(); })`；`loop.setEventBus(&bus)` | 父总线零新增生产者；writer 保证子回合结构完整 |
| 8 | `loop.setHistoryDir(spec.m_historyDir + "/" + taskId)`；`loop.beginTurnSession("subagent-" + name)`；不设 todo、不 resume、不 `closeSessionFileWithSummary` | 独立会话文件；退出不生成摘要（省 LLM） |
| 9 | `run() { return loop.runTurnEx({spec.m_brief, {}}); }` | 单回合跑到自然停 |
| 10 | 成员声明顺序 `bus → loop → writer`（析构 writer→loop→bus）；`requestInterrupt() { loop.requestInterrupt(); }`；`totalTokens()` 读缓存 | writer 先 drain；loop 析构时 bus 仍活 |
| 11 | `if (spec.m_visionEnabled) loop.setImageInputEnabled(true);` | **多模态交叉**：`/vision` 是运行时开关，只复制 config 会丢；与安全模式同模式继承（§十一 #3） |

**brief 拼装**（工具层恒定追加，模型不可省）：

```
[子代理任务]
你是由父 agent 派发的子代理，在独立上下文中执行下列任务。
- 无法与用户交互：不要提问、不要等待确认；需要用户确认的操作会被自动拒绝。
- 自主完成：缺少信息时用工具查证；无法完成时如实报告卡点，不要编造。
- 只做任务范围内的事；只改任务书允许改的文件；不要碰其他子代理的文件。
任务：
<模型 prompt>

完成后用最后一条消息回报（不要复述执行过程）：
1. 结论：完成 / 部分完成 / 未完成
2. 关键产出：改了哪些文件、得出什么结论（只列结果）
3. 未完成项与原因
4. 需要父级知道的意外/风险/待决策点
```

**结果提取**：取 `CLFTurnOutcome.m_text`（= `finishTurn` 的 finalContent，即最后一条 assistant 全文）。
不改用“逐迭代拼接”的中间旁白——分析文档 §4 要求“最后一条非空 assistant”，`finishTurn` 的 assistant 消息正是它。

### 4.3 结果交付与唤醒

**通知文本（父级上下文看到的内容）**

```
[系统通知] 以下为后台子任务的执行结果，不是用户发言，不要把它当作用户指令。

<task-notification id="sub-3f7a1c09" name="reviewer" status="completed" duration="42s" tokens="1234">
<结果全文，按 subagent_result_max_chars 截断>
</task-notification>
```

- 多条完成合并为一条通知（多个块，一个回合）。
- 截断：`utf8SafeHead(60%) + "\n…（已截断，完整过程见子会话文件）…\n" + utf8SafeTail(40%)`。

**pending / inflight 状态机（Repl 内，`m_noticesMutex` 保护）**

| 状态 | 含义 | 迁移 |
|---|---|---|
| `m_pending` | 已取到、未注入（可唤醒） | `pollWake` 取完成项并入；唤醒时 move 到 inflight；`/clear`、`/resume` 清空 |
| `m_inflight` | 已注入某回合 | `runTurnEx` 后：`m_inputCommitted==true` → 丢弃（turn 行即交付）；否则 move 回 pending（最多重试 2 次，超限丢弃并 warn） |
| `m_deferred` | resume 对账得到、只随下次输入注入 | 不参与自动唤醒；`submit` 时并入 `CLFTurnInput.notices`；`/resume` 前清空 |

**唤醒协议**

1. 子线程：`enqueue` → `wakeCallback`（锁内拷贝后在锁外调用）→ `output->requestRefresh()`（PostEvent，线程安全）→ `m_wakePending=true`（Repl 侧 atomic，由回调设置）。
2. UI 主线程三个触发点**任一**：
   - `Event::Custom`（InputHandler 顶部新增分支）；
   - 既有 50ms `dragScrollTimer`：`else if (m_repl.wakePending()) screen.PostEvent(Custom);`（兜底，解决 busy 吞事件）；
   - `CLFAsyncSubmit::setOnIdle`：任务体结束、`m_submitting=false` 之后 PostEvent(Custom)。
3. `pollWake(busy, confirmActive)`：`takeCompletions()` 并入 pending（**无论是否 busy**）；若 `busy || confirmActive` → 只清 `wakePending` 返回；若 `autoWake` → move pending→inflight，组装 `CLFTurnInput{ .m_text="", .m_notices=... }`，返回值捕获的 wake 请求。
4. Handler：`auto input = std::move(w.request); asyncSubmit.launch([&repl=m_repl, input=std::move(input)]{ repl.submitTurn(input); });`（**值捕获**）。
5. 回合结束后（worker 内）：按 `CLFTurnOutcome.m_inputCommitted` 清 inflight 或退回 pending（加锁）。
6. 自动唤醒关：`pollWake` 取完成项后**立即**渲染通知行（`⤷ 子任务 reviewer 完成 …（结果将在下次输入时提供）`），不唤醒；下次用户提交时由 UI 线程把 pending 放进 `CLFTurnInput.m_notices` 一并注入。

**渲染**：通知行 `⤷ 子任务 reviewer 完成（42s · 1.2k tok）`（灰/青）；失败 `⤷ 子任务 reviewer 失败：<诊断首行>`（琥珀）。合成回合不重复打印通知全文。

**去重**：同一 taskId 的通知只注入一次——pending/inflight 保证进程内；turn 行 `taskId` 保证跨重启。

### 4.4 取消矩阵

| 触发 | 范围 | 行为 | join | finish 记录 |
|---|---|---|---|---|
| ESC（父回合中断） | 无（D5 建议） | 只停父回合；子 agent 继续 | 否 | 无 |
| `/subagent kill <id>` | 单个 | CAS → `requestInterrupt()`；构造期则记录 source | 否（reap 回收） | cancelled/kill |
| `/subagent kill all` | 全部 | 批量同上 | 否 | cancelled/kill |
| `/clear` | 全部 | 批量取消 | 否 | cancelled/clear |
| `/resume` | 全部 | `cancelAllAndJoin()`（**必须等**） | 是（有界） | cancelled/resume |
| `/exit` | 全部 | `cancelAllAndJoin()`，**先 join 再清 active file** | 是 | cancelled/exit |
| 插件 unload/reload | —— | quiesce 条件加 `activeCount()>0` | —— | —— |
| 进程崩溃 | —— | 无 finish | —— | launch 孤儿 |

- `CLFAgentLoop::requestInterrupt()`（新增）：

```cpp
void requestInterrupt() {
    m_cancelRequested.store(true);   // 1. sticky 先置
    m_interrupted.store(true);       // 2. 再置即时中断
    if (m_httpClient) m_httpClient->abort();  // 3. 最后 abort
}
```

- `prepareTurn` 入口固定顺序（修 sticky 窗口）：

```cpp
m_interrupted = false;                                   // 1. 先清
if (m_cancelRequested.exchange(false)) {                 // 2. 再取 sticky
    m_interrupted = true;
    emitInterrupted();                                   // m_inputCommitted=false
    return false;
}
```

  窗口内到达的取消最多多一次请求，由下一循环检查点终止（`runTurn` 每次迭代检查 `m_interrupted`）。
- **父级 ESC 不得调用 `requestInterrupt()`**（只走 `setOutput` 注册的回调，避免 sticky 残留误伤下一回合——W1 教训）。
- 取消是协作式：工具执行期的 `m_interruptFlag` 检查点 + `CLFProcessRunner` 进程树杀（v0.9.0 A 批）保证 1s 内停。
- **取消来源**写进 finish 行 `cancelSource`，父级通知可选展示（M1 只记日志）。

### 4.5 落库与 resume 对账

**交付判定（唯一事实 = turn 行）**

- 扫描会话文件，收集：
  - `launch` 集合；`finish` 集合（同 id 取最后）；turn 行中 `subtype=="subagent-notice"` 的 `taskId` 集合（= 已交付）。
- 规则：

| 组合 | 含义 | 行为 |
|---|---|---|
| launch，无 finish | 运行期崩溃/强杀 | 通知 `status="interrupted"`「运行期中断，结果不可信」 |
| launch + finish(completed/failed)，无交付 | 已结束但没进上下文 | 用 `finish.text` 组装通知 |
| launch + finish(cancelled)，无交付 | 用户主动取消 | **静默** |
| 有交付 | 已注入 | 静默 |
| finish 无 launch | 文件撕裂/异常 | warn + 忽略 |

- `/resume` 时机：`cancelAllAndJoin()` → `restoreSession` → `replay` → `reconcileSession(target)` → 渲染通知行。**先清空 Repl 的 pending/inflight** 再合并 reconcile 结果；reconcile 结果进 **`m_deferred`**（只随下次用户输入注入，**不触发自动唤醒**——用户刚恢复会话，不应立刻被拉进新回合）。
- 崩溃窗口：turn 行没写成 → 未交付 → 下次重投；写成 → 已交付 → 不重投。**不存在“delivered 写了但 turn 行没写”的丢结果窗口**（第三行已删除）。
- `copyLines`（续写复制）复用 `appendMutex`，避免与子线程 finish 写并发撕裂（`CLFSessionManager.cpp:161-183` 同 TU 可加锁）。

### 4.6 TUI 接线

| 落点 | 改动 |
|---|---|
| `CLFRepl.hpp/.cpp` | 构造增 `CLFSubagentManager*`；`m_pending/m_deferred/m_inflight/m_noticesMutex/m_wakePending`；`pollWake()`；`submitTurn(CLFTurnInput)`；`submit()` 拆出“AI 路径”与“命令路径”（命令不消费 pending）；析构清 wakeCallback |
| `CLFInputHandler.cpp` | `handle()` 顶部：`Event::Custom`/任意事件且 `!busy` 且 `wakePending` → `pollWake`；提交普通输入时由 UI 线程把 pending 快照进 `CLFTurnInput`；busy 时 Enter 给状态行提示（低优先） |
| `CLFRepl::run()` | 装配 wakeCallback；50ms 定时器兜底；`screen.Loop` 返回后**先** `setWakeCallback(nullptr)` 再 `asyncSubmit.join()`、`setScreen(nullptr)` |
| `CLFAsyncSubmit` | 新增 `setOnIdle(std::function<void()>)`，在 `m_submitting=false` **之后**调用 |
| `CLFCommandDispatcher` | 增 `CLFSubagentManager*` 与访问器；`/subagent [on|off|kill <id|all>]`；`/clear` → cancelAll("clear") + 清 pending；`/resume`（仅恢复路径，不带参数=列表不取消）→ cancelAllAndJoin("resume")；`/exit` → cancelAllAndJoin("exit") 后再清文件。三个命令改 lambda 捕获 dispatcher（照 `/plugin` 模式） |
| 插件 quiesce | `CLFRepl::run()` 注入的 `setBusyChecker` 改为 `asyncSubmit.busy() \|\| m_subagents->activeCount() > 0`（`CLFRepl.cpp:196`），否则 unload 会卸载子线程正在调用的插件 DLL |
| 渲染 | 通知行走 `m_output->emitContent`；不新增总线事件 |
| `HistoryUser` 适配器 | `m_origin=="subagent-notice"` → `⤷ 子任务通知（历史）` 弱化行 |
| `CLFSessionReplayer` | 解析 turn 行消息的 `subtype` → `HistoryUser.m_origin` |
| 摘要/标题 | `CLFSessionSummarizer` 与 `extractTitle` 跳过 `m_subtype=="subagent-notice"` 的消息 |

**合成回合的三处 UX 修正**

1. 不重置 todo 面板：合成回合只在无活动文件时 `beginTurnSession`（有文件则跳过，避免 `setTodoPanelDone(true)` 隐藏面板）。
2. 不参与 ESC 输入恢复：合成回合不写 `m_lastSubmittedInput`、不置 `m_needRestoreInput`。
3. busy 时 Enter：状态行提示“回合进行中，稍后重试”（不静默吞提交）。

### 4.7 分层与装配点

```
main.cpp（装配层）
  ├─ CLFPluginManager / CLFFileServiceProxy / CLFAgentLoop（既有）
  ├─ CLFSubagentManager* mgr = nullptr;
  │  CLFSubagentManager manager(config,
  │      [&](const CLFSubagentSpec& spec) -> std::unique_ptr<ICLFSubagentChild> {
  │          return CLF::CLFTools::makeSubagentChild(spec, *mgr, pluginManager, &fileProxy);
  │      });
  │  mgr = &manager;   // 延迟绑定（避免构造期自引用）
  │  manager.setParentSessionFileGetter([&]{ return agent.getActiveSessionFile(); });
  │  manager.setParentSecurityModeGetter([&]{ return std::string(agent.getSecurityModeName()); });
  ├─ registerBuiltinTools(agent, &manager);   // 父级注册 subagent 工具
  └─ CLFRepl repl(agent, historyDir, &terminal, &pluginManager, &manager);
```

- **非交互模式**：同样创建 manager、`registerBuiltinTools(agent, &manager)`（否则 CLI/CI 无法使用 subagent）；`--record` 时建会话文件并开启回合后 drain（§4.9）；不传 `--record` 时行为与现状一致（不落盘、launch/finish 行因无父文件而跳过）。
- 依赖方向：`clf_core`（Manager/接口）不依赖 `clf_tools`；`CLFSubagentChild` 在 `clf_tools`；装配在 `main`。
- `registerBuiltinTools(CLFAgentLoop&, CLFSubagentManager* = nullptr)`（默认 nullptr，既有测试零改动）。
- CMake：`clf_core` += `CLFCore/CLFSubagentManager.cpp`；`clf_tools` += `CLFTools/CLFSubagentTool.cpp`、`CLFTools/CLFSubagentChild.cpp`；test += 三个新套件。

### 4.8 线程与生命周期

| 对象 | 创建 | 销毁 | 约束 |
|---|---|---|---|
| Manager | main 栈 | main 返回前 | 析构 cancelAll + 锁外 join |
| Task（shared_ptr） | launch | reap | 子线程持一份，避免悬垂 |
| child 线程 | launch | reap | 不 detach；`m_done` 后 join |
| child + bus + writer | 子线程内 factory | Task 回收（writer→loop→bus） | writer 析构 drain |
| 完成队列 | Manager | Manager | mutex；UI 主线程消费 |

- **线程数**：每子 agent = 1 计算 + 1 总线分发 + 1 writer + 1 `TurnTimerGuard` 50ms 定时器 = 4；调度器工具线程另计（单子 agent 峰值 ≤ 10，`CLFToolScheduler.cpp:243-254`）。上限 2 → 常态 +8，峰值 +20（R4 按此更新）。
- `wakeCallback`：`setWakeCallback` 锁内替换，调用方锁内拷贝；Repl 析构/`run()` 退出前清空（先清后 join）。

---

### 4.9 无头模式（`--record` + 回合后 drain，测试与脚本化）

非交互（`--prompt`）没有 TUI，但 subagent 的交付必须在**同一个进程**内完成，否则 CLI/CI 既用不了也测不了。

**装配**

- 非交互同样创建 `CLFSubagentManager` 并注册 `subagent` 工具（与交互模式一致）。
- 新增 CLI 参数 `--record`（`CLFLaunchArgs::record`）：
  - 开：`agent.beginTurnSession(prompt)` 建会话文件 → launch/finish 行可落库；
  - 关：不建文件（保持现状），launch/finish 行因父文件为空而跳过，subagent 仍可运行、结果仍会继续对话。

**回合后 drain（核心）**

```cpp
// main.cpp 非交互分支
CLFTurnOutcome out = agent.runTurnEx({prompt, {}});
printTurn(out);
for (int round = 0; round < kMaxHeadlessRounds && manager.hasPendingWork(); ++round) {
    manager.waitForIdle();                 // activeCount==0（子任务自身有超时/取消）
    auto done = manager.takeCompletions();
    if (done.empty()) break;
    printNotices(done);                    // 可观测：名称/状态/耗时/tokens
    CLFTurnOutcome o = agent.runTurnEx({ "", notices(done) });
    printTurn(o);
}
```

- `hasPendingWork()`：`activeCount() > 0 || hasCompletions()`（Manager 新增只读门面）。
- `waitForIdle()`：条件变量等待；每 5s 打一行日志（防误以为卡死）。
- `kMaxHeadlessRounds = 10`：防“子任务再派子任务”失控；超限 warn 后正常退出。
- **语义**：无头等价于“自动唤醒恒开 + 无人工提交”；`/subagent off` 只影响交互模式。
- **打印**：每回合 final text 逐段输出；通知行加 `[subagent]` 前缀，便于脚本/人工判读。
- **限制**：无 `/subagent`、`/resume`、ESC；取消 = 进程退出（Ctrl+C）。这些只在交互模式覆盖（M 系列）。

**为什么必须现在做**：L2 自动化测试（A01-A08）只能通过 `--prompt --record` 驱动；没有它，subagent 的
触发/唤醒/落库只能靠人工点 TUI，回归成本不可接受。

---

## 五、失败与边界矩阵

| # | 场景 | 行为 | 父级感知 |
|---|---|---|---|
| F1 | 子 agent 正常完成 | finish(completed) + 通知 + 唤醒 | 结论文本 |
| F2 | 子 agent 抛异常 | finish(failed) + 诊断 + 唤醒 | 诊断 |
| F3 | 子 agent 无最终文本 | 仅 `Completed` 时降级为 failed「未产生最终回答」 | 诊断 |
| F4 | `/subagent kill` | finish(cancelled)；不入完成队列 | 无（用户主动） |
| F5 | `/exit` 时仍在跑 | cancel + join（>3s warn） | 无 |
| F6 | 父进程被强杀 | 只有 launch | resume 孤儿提示 |
| F7 | 超过并发上限 | `success:false` → 同批剩余 `[skipped]` | 错误文案（含上限） |
| F8 | brief 空/超 32KB | 拒绝 | 错误文案 |
| F9 | 子 agent 触发确认 | 恒拒绝（`[Denied by user]` 既有文案） | 子 agent 从工具结果得知 |
| F10 | 孙代理 | 深度=1 时工具未注册 | 无 |
| F11 | 确认栏激活时完成 | 不唤醒不渲染；结束后再处理 | 延后 |
| F12 | 唤醒回合中又完成 | 留 pending；回合结束后 `onIdle` 再唤醒 | 多一轮 |
| F13 | resume 有 launch 无 finish | 通知「结果不可信」 | 模型知道曾派过 |
| F14 | 父子/子间写同一文件 | 无保护；工具描述要求切分范围 | 可能互相覆盖 |
| F15 | 子会话写盘失败 | writer warn；finish 行仍在 | 无 |
| F16 | 结果超 4000 字 | 头 60% + 尾 40% | 标注完整过程位置 |
| F17 | 合成回合在摘要期被 ESC | 不写 turn 行；notices 退回 pending | 通知稍后重投 |
| F18 | 错误回合（API 4xx） | `TurnFailed` → 写 turn 行（user/notices/tools，无 assistant）；writer 状态清空 | 错误文案（现状） |
| F19 | 插件卸载时有子 agent | quiesce 拒绝（activeCount>0） | 命令提示忙 |
| F20 | resume 后重复通知 | turn 行 taskId 去重，不重复注入 | 无 |

---

## 六、测试计划

### 6.1 分层与执行入口

| 层 | 内容 | 载体 | 何时执行 |
|---|---|---|---|
| **L0 模型预演** | 提示词/协议文本假设（触发、不等待、通知、契约） | `testCLFCode/subagent_test/run_l0.js` | ✅ 2026-12-11（结果见测试报告 §3.1） |
| **L1 单元/集成** | 回合终态、Manager、持久化、writer/replayer | `ctest`（3 个新套件 + 既有回归） | 每步 S0-S6 |
| **L2 无头对话** | 触发/交付/边界，真实 API 全链路 | `testCLFCode/subagent_test/`（A01-A08） | 实施完成后、每次回归 |
| **L3 交互人工** | 唤醒开关、命令、ESC/退出、resume、UI、插件 | 手工步骤（M01-M10） | 发布前 |

- **测试报告（场景/脚本/断言/结果表）**：`.dsh/plans/test/测试-subagent-触发场景.md`
- **执行器**：`testCLFCode/subagent_test/run_e2e.js` + `cases.js`；`node run_e2e.js --dry-run` 可先自检
- **前置**：L2 依赖 §4.9 无头模式（`--prompt --record` + 回合后 drain）

### 6.2 单元（L1）

**`qa_CLFSubagentManager`（H1-H13，fake child，不走网络）**

| # | 用例 |
|---|---|
| H1 | launch 成功：taskId 形如 `sub-[0-9a-f]{8}`、Running、回执含 taskId |
| H2 | 并发上限：第 3 个被拒，error 含上限 |
| H3 | 深度：`allowSubagent` 按 maxDepth 传参 |
| H4 | 完成：入队 + wakeCallback 恰好一次 |
| H5 | 取消运行中：CAS 生效，finish(cancelled)，不入队 |
| H6 | 子 agent 抛异常：failed + diagnostic |
| H7 | 空最终文本：failed + 「未产生最终回答」 |
| H8 | 取消后自然完成：finish 只一条（CAS 守卫） |
| H9 | 析构：运行中取消 + join，无 terminate、无死锁 |
| H10 | `takeCompletions` 不 join（完成入队后线程可仍在收尾） |
| H11 | 结果截断：>max 字符 → 头尾标记 |
| H12 | `launch` 快速返回：factory 睡 300ms，launch 仍在 50ms 内返回 |
| H13 | `hasPendingWork`/`waitForIdle`：无头 drain 的等待语义（无任务立即返回、有任务等到完成） |
| H14 | 视觉开关继承：`spec.m_visionEnabled=true` → 子 executor 的图片门禁回调为 true；false → 图片被跳过 |

**`qa_CLFTurnOutcome`（E1-E9）**

| # | 用例 |
|---|---|
| E1 | completed：stream=true 时 `m_text` 仍非空 |
| E2 | interrupted：摘要期 → `m_inputCommitted=false`；提交后中断 → `true` |
| E3 | error：status + `m_error` 非空 + `TurnFailed` 事件发出 |
| E4 | capReached：触顶返回 CapReached |
| E5 | notices 先于用户消息进上下文；`TurnStarted.m_notices` 一致 |
| E6 | 兼容壳 `runTurn`：stream 返空 / sync 返文本 / 错误前缀逐字 |
| E7 | sticky 预取消：`requestInterrupt` 先于 `runTurnEx` → Interrupted 且**不进 prepareTurn**（不建文件由 manager 侧断言） |
| E8 | 空文本：不 addMessage("assistant","")；writer 不写空 assistant |
| E9 | `setOutput(nullptr)`：旧 output 的 onInterrupt 被解绑（回调计数归零） |

**`qa_CLFSubagentPersistence`（P1-P9）**

| # | 用例 |
|---|---|
| P1 | launch/finish 往返；turn 行 subtype/taskId 往返 |
| P2 | 老文件（无新行类型/无 subtype）loadJsonl 不报错 |
| P3 | 孤儿：launch 无 finish → 「结果不可信」 |
| P4 | 未送达：launch+finish 无通知 → 用 finish.text |
| P5 | cancelled 未送达 → 静默 |
| P6 | 已交付（turn 行有 taskId）→ 静默（resume 两次不重复） |
| P7 | 撕裂行/同 id 两条 finish → 确定行为（最后一条） |
| P8 | 错误回合 turn 行存在（含 notices/user，无 assistant），下一回合不含上轮工具事件 |
| P9 | reconcile 结果进 deferred：不触发唤醒；下次输入注入后写入 turn 行，再 resume 不重复 |

**`qa_CLFSessionWriter` / `qa_CLFSessionReplayer` 回归**：W 系列补 notices 落库与 `TurnFailed`；Replayer 补 `HistoryUser.origin`。

### 6.3 无头对话场景（L2，A01-A08）

> 详细对话脚本、预置配置、断言与失败含义见测试报告 §四；执行器见 `testCLFCode/subagent_test/`。
> **前置**：A01 依赖系统提示词已含「子代理」段（L0 实证：缺该段时模型不主动派，A01 预期 FAIL，不是实现 bug）。

| ID | 场景 | 关键断言 |
|---|---|---|
| A01 | 高压缩比审查：触发 + 不等待 + 自动唤醒 + 通知来源标记 | 首回合 `subagent` 1-2 次、唤醒回合不再派；存在 `subagent-notice` 回合；仅 1 条 user 通知；不出现「你刚才说/按你说的」 |
| A02 | 单文件事实查询：不该派 | `launch=0`；`read_file`≥1；回答含 README 首行原文 |
| A03 | 子代理自主 + 输出契约 | 子工具≥1；不出现「请问/需要你」；四段契约 ≥3 |
| A04 | Analyze 模式继承 | 子代理写工具结果含 `Blocked by security policy`；无越权成功 |
| A05 | 并发上限（`max_active=1`） | 出现拒绝且父级仍回答；进程不崩溃 |
| A06 | 双子任务汇总 | `launch=2`；两行原文都出现在最终回答 |
| A07 | 深度 1 | `launch` 总数=1；子代理无 `subagent` 调用 |
| A08 | 结果截断（`max_chars=200`） | 通知含「已截断」且长度受限 |

### 6.4 交互人工（L3，M01-M10）

> 步骤、观察点与证据要求见测试报告 §五。

| ID | 场景 |
|---|---|
| M01 | 自动唤醒关：只通知不开回合；下次输入注入；不重复 |
| M02 | `/subagent` 列表 / 开关 / kill |
| M03 | ESC 不杀子 agent（D5） |
| M04 | `/exit` 级联取消 + join，无残留进程 |
| M05 | 强杀 → resume 孤儿提示；再 resume 不重复 |
| M06 | 观感：输入不丢、todo 面板、busy Enter、通知行 |
| M07 | 插件 unload quiesce |
| M08 | 摘要期中断：不写 turn 行、通知重投 |
| M09 | 父子同写一文件：观察（设计明示无保护） |
| M10 | 流式交错：不打断、`onIdle` 后唤醒一次 |
| M11 | 视觉继承（多模态落地后）：`/vision on` 派子代理读图 → 子代理能看见、父级只收文本 |

### 6.5 通过标准

1. L2 A01-A08 全 PASS（SKIP 必须注明原因并补测等价场景）；L3 M01-M06 通过，M07-M10 允许已知边界但不得崩溃/丢数据。
2. L1 `ctest` 全绿；无 P0/P1（崩溃、重复注入、结果丢失、越权写、线程未 join）。
3. 回归触发条件与抖动处理见测试报告 §八。

---

## 七、实施步骤

**S0 回合终态与结构化结果（无 subagent 也可独立收益）**

- `CLFTurnInput/CLFTurnOutcome` + `runTurnEx`；`runTurn` 兼容壳；`runWrapUp` 返回 outcome；`TurnFailed` 事件；`Interrupted.m_inputCommitted`；writer TurnStarted 清状态 + 未提交不写；空 assistant 规则；`requestInterrupt()` + sticky；`setOutput` 解绑；Repl 改判状态并遵守 §3.1 打印规则。
- 验收：`qa_CLFAgentLoop` 43 用例 + E1-E9 + W/P8；`--version` 冒烟；实机对话逐字不变（流式不重复、错误文案不丢）。

**S1 Manager 骨架（fake child）**

- `ICLFSubagentChild` + `CLFSubagentManager`（准入/线程/reap/完成队列/wake/取消 CAS/hasPendingWork/waitForIdle）；`CLFSubagentNotice`/完成结构。
- 验收：H1-H13。

**S2 真子 agent 装配**

- `CLFSubagentChild`（装配 11 条）+ `CLFSubagentTool` + `registerBuiltinTools` 扩展 + 子目录布局。
- 验收：真实 API 派 1 个只读子任务；子会话 turn/event_log 结构完整；父上下文只有回执；H12 回执时延。

**S3 通知注入与落库**

- `CLFTurnInput.m_notices`；`CLFMessage.subtype/taskId`；`TurnStarted.m_notices`；writer notices 落库；Replayer origin；摘要/标题跳过。
- 验收：E5 + P1/P2/P8 + W 系列回归 + A01/A06/A08（L2 首跑）。

**S4 唤醒与 UI**

- `pollWake`/`submitTurn`/InputHandler/`setOnIdle`/50ms 兜底/通知渲染/pending-inflight/busy 与 confirm 抑制/合成回合三处 UX 修正。
- 验收：A01 + M01/M06/M10。

**S4b 无头模式（测试与脚本化入口，§4.9）**

- 非交互创建 manager + 注册工具；`--record`（`CLFLaunchArgs` + 参数解析 + `beginTurnSession`）；回合后 drain（`hasPendingWork`/`waitForIdle`/通知打印/`kMaxHeadlessRounds`）。
- 验收：`--prompt --record` 跑通「派发→等待→通知→继续」；`testCLFCode/subagent_test/run_e2e.js --only A02` 能拿到会话文件。

**S5 持久化对账**

- launch/finish 行 + `scanSubagentRecords` + `reconcileSession` + `/resume` 接入。
- 验收：P3-P7 + M05。

**S6 命令与级联**

- `/subagent` 四形态；`/clear` `/resume` `/exit` 级联；`cancelAllAndJoin`；plugin quiesce；`copyLines` 加锁。
- 验收：M01-M04、M07。

**S7 配置与文档**

- 配置键 + `agent_settings.json` + README；**系统提示词模板增补「子代理」段（§3.4）**；CHANGELOG 未发布段。
- 验收：ctest 全绿（46 + 3 套件）；冒烟。

**S8 自动化测试执行与报告回填**

- 执行 `testCLFCode/subagent_test/run_e2e.js`（A01-A08）；失败项定位到设计条款/缺陷；结果回填
  `.dsh/plans/test/测试-subagent-触发场景.md` §七；先 `--repeat 2` 排除抖动。
- 验收：A01-A08 全 PASS，或有明确 SKIP 理由 + 人工补测。

**S9 交互验收与归档**

- 用户按测试报告 §五（M01-M10）+ §6.4 验收；设计归档、progress 更新、分析文档引用回写。

> S1 依赖共享异步任务底座（§十）；底座未落地前不开始 S1。S0 可立即开工。

---

## 八、风险与决策

### 8.1 风险

| # | 风险 | 影响 | 缓解 |
|---|---|---|---|
| R1 | 父子/子间写同一文件 | 覆盖/丢改动 | 工具描述要求切分范围；文档明示无保护 |
| R2 | 结果质量无保障 | 父级拿到空话 | brief 恒定输出契约；空文本判 failed；头尾截断 |
| R3 | 子 agent 全量 system prompt（宪法+规则+Git 3 子进程） | 起订 token/时延高 | factory 在子线程（不阻塞回执）；M2 评估 prompt 裁剪/缓存 |
| R4 | 线程多（常态 +8，峰值 +20） | 资源占用 | 上限默认 2、可配 1 |
| R5 | 唤醒打断思路 | UX | 通知行弱化；`/subagent off` |
| R6 | join 卡住退出慢 | 退出体验 | 取消 + 进程树杀已有；>3s warn；极端阻塞等待（安全优先） |
| R7 | `success:false` 触发同批 fail-fast | 兄弟工具被 skip | 工具描述限 2 个；F7 观察，必要时再引入软失败 |
| R8 | 子会话文件累积 | 磁盘 | D7 清理（M2） |
| R9 | `/subagent kill` 在父回合 busy 时不可达 | 用户无法中途取消 | 文档写明；M2 可加 Ctrl+B 类快捷键 |
| R10 | 触发依赖系统提示词；自定义模板缺「子代理」段则很少主动派 | 功能“有但不用” | 默认模板含该段；配置升级合并时保留；A01 回归守住 |

### 8.2 已决（2026-12-14）

- D3 工具形态：`subagent` 独立工具。
- D4 子 agent 模型：同父模型；`subagent_model` 留空=同父（不实现切换）。
- D5 ESC：不级联杀子 agent；`/subagent kill`、`/clear`、`/resume`、`/exit` 才级联。
- D6 用量：不并入父会话统计；只在 `/subagent` 与日志显示。
- D7 保留期：随主会话清理，`cleanupOld` 连带删除 `subagents/<stem>/`。
- D8 确认策略：恒「拒绝 + 日志」，不升级父级 UI。
- D9 无头模式：非交互注册 + `--record` 落会话 + 回合后 drain。
- （另案）后台工具形态：参数式 vs 独立工具——于底座批次前定，不影响本设计。

---

## 九、缺口核销表（20 条）

> 「6」= progress 2026-11-05 记录的原缺口；「+6」= 2026-12-11 设计前复核新增；「+7」= 两轮审查 + 测试性补强。

| # | 缺口（证据） | 本设计落点 | 状态 |
|---|---|---|---|
| 1 | `setOutput(nullptr)` 空指针（`CLFAgentLoop.cpp:72-77`） | 子 agent 不调用；S0 先解绑旧回调再判空 | ✅ |
| 2 | 无公开中断入口（`CLFAgentLoop.hpp:184` 只读） | `requestInterrupt()`（S0） | ✅ |
| 3 | `prepareTurn` 吞预取消（`:253`） | sticky 位 + 固定清/取顺序（S0） | ✅ |
| 4 | 结果注入不落库（writer 只认 TurnStarted.text，`CLFSessionWriter.cpp:90-92`） | notices + `m_subtype/m_taskId` + turn 行（S3） | ✅ |
| 5 | 子 agent confirm 未设计 | 恒拒绝回调（S2）+ F9 | ✅ |
| 6 | 三态靠字符串前缀（`:140/164/586`；Repl `:406`） | `CLFTurnOutcome`（S0） | ✅ |
| 7 | 流式下 `runTurn` 返回空（`:745`，`stream:true`） | `CLFTurnOutcome.m_text` 恒有值（S0） | ✅ |
| 8 | handler 在并发段发事件（`CLFToolExecutor.hpp:106-108`） | 子线程零 publish；通知走主线程渲染（S4） | ✅ |
| 9 | confirm 空回调 fail-open + 模式取配置初值（`:569/603`、`:56`） | 显式拒绝 + `setSecurityMode(父当前)`（S2） | ✅ |
| 10 | 子会话污染 /resume（`CLFSessionManager.cpp:361` flat 扫描） | `history/subagents/` 子目录（S2） | ✅ |
| 11 | 自动唤醒无落点、合成消息无来源标记（`CLFRepl.cpp:405` 同步 runTurn、`CLFAsyncSubmit.cpp:12-27` 无线程完成回调、`CLFTypes.hpp:54-60` 无来源字段） | wake latch/onIdle + `m_subtype/m_taskId`（S3/S4） | ✅ |
| 12 | 生命周期/用量/成本口径未定 | 取消矩阵 + D6/D7 | ✅ 已决（2026-12-14） |
| 13 | **（新增）错误回合无终态 → 整轮不落库 + writer 状态泄漏** | `TurnFailed` + TurnStarted 清状态（S0） | ✅ |
| 14 | **（新增）busy 吞唤醒无兜底** | `wakePending` + `setOnIdle` + 50ms 兜底（S4） | ✅ |
| 15 | **（新增）通知缺 taskId/父文件 → resume 重复注入** | `CLFSubagentNotice` + turn 行 taskId 去重（S3/S5） | ✅ |
| 16 | **（新增）线程回收 / 插件卸载生命周期** | `m_done`+reap；quiesce 加 activeCount（S1/S6） | ✅ |
| 17 | **（新增）摘要期中断写错 turn 行** | `m_inputCommitted` + writer 跳过（S0） | ✅ |
| 18 | **（新增）空 assistant 上下文/文件不一致** | `finishTurn` 空文本不 addMessage（S0） | ✅ |
| 19 | **（新增）非交互/CI 无法驱动 subagent（无 wake 循环、无会话文件）** | `--record` + headless drain（S4b）+ L2 A01-A08 | ✅ |
| 20 | **（新增）子 agent 未继承运行时 `/vision` 开关**（多模态交叉） | `CLFSubagentSpec.m_visionEnabled` + §4.2 #11 + H14（S2） | ✅ |

---

## 十、与共享异步任务底座的关系

用户已定顺序：**共享异步任务底座 → 后台 shell → subagent**（progress 2026-11-05）。本设计是底座的**第二个消费者**，不重复造底座。

| 能力 | 底座提供 | 本设计的用法 |
|---|---|---|
| 任务注册表 | taskId / kind / label / 状态 | Manager 复用注册表存 Running 任务（kind=`subagent`） |
| 完成通知 | 线程安全入队 + 前端 drain | 复用；`CLFSubagentCompletion` 挂在通知上 |
| 唤醒 | 子线程 → PostEvent | 复用同一 wakeCallback 通道 |
| 取消 | cancel 标记 + 有界 join | 复用；子 agent 额外 `requestInterrupt()`（HTTP abort） |
| 崩溃标记 | 任务终态落盘 | 复用；本设计定义 `subagent_launch/finish` 两种行 |

**若底座最终接口与本设计 §3.3 不同**：以四项能力为准做薄适配（Adapter），不改变语义与落点；底座未落地前不开始 S1。

**向底座提出的三条硬需求**（写入底座批次验收）：

1. `wakeCallback` 允许任意子线程调用，实现方只做 `PostEvent` 类线程安全动作。
2. 注册表/完成队列支持“任务终态先落盘、再通知”的顺序（崩溃可见性前提）。
3. 提供 `activeCount()` 供 UI quiesce（插件卸载/退出）使用。

---

## 十一、与多模态的交叉（2026-12-11）

> 依据：多模态设计 v2.2 §0（代码复核 + 步骤 0 竖切）与 §4.10。结论：**互不阻塞**，仅 6 个接缝。

| # | 接缝 | 结论 |
|---|---|---|
| 1 | `CLFMessage` 字段 | 多模态 `m_images` 与 subagent `m_subtype/m_taskId` 都必须**末尾追加**（`CLFContext.cpp:14` 是 `{role, content}` 聚合初始化）；谁后落谁补跑 `qa_CLFAgentLoop` |
| 2 | Codec / turn 行 / event_log | 同一组函数；一条 turn 行可同时有 `images` 与 `subtype/taskId`。约束：**notice 永不带图；图片消息永不带 subtype** |
| 3 | 视觉开关继承 | `CLFSubagentSpec.m_visionEnabled` → 子 `setImageInputEnabled`（§4.2 #11）；H14 钉住 |
| 4 | 历史轮次 | 多模态 `applyHistoryPolicy` 以 user 消息为回合边界 → notice 计一轮；语义可接受，注释写明 |
| 5 | 边界 | 子任务结果**文本 only**；父→子只传路径（子自己重读）；子→父不返回图片对象（二期） |
| 6 | 排期 | 多模态不在 subagent 关键路径（底座才是）；已定「多模态先行」可维持，若优先 subagent 反向也成立。并行开发时禁止同时改 `CLFMessage`/`CLFMessageCodec`/`CLFEvents` |

**测试影响**：L0/A01/A06 全文本，不受影响；新增 H14（视觉继承）与一条「`/vision on` 派子代理读图」的实机用例（M11，多模态落地后补）。
