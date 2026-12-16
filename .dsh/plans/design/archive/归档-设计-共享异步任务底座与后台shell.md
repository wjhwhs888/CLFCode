状态：已批准

# 设计-共享异步任务底座与后台 shell

- **日期**：2026-12-16
- **基线**：master `7ce91c3`（S0 已完成；B 分析已批准）
- **上游**：`.dsh/plans/analysis/分析-共享异步任务底座与后台shell.md`（**已批准 2026-12-16**）。用户回复“继续”视为接受分析及建议：**D-B1 独立宿主管辖工具 `run_command_background`；D-B2 底座在 `clf_core`；D-B3 后台独立运行上限；D-B4 有界内存摘要（首版不刷 stdout、完整日志为后续可选）；D-B5 终态先落盘再通知、重启不重连；D-B6 ESC 不杀后台、显式取消/退出级联、用户取消不自动唤醒；D-B7 并发/保留保守可配置**。
- **批准记录（2026-12-16）**：设计 draft（`e930a59` + 自审修订 `f3520c6`）提交后，用户在被询问“回复批准或继续”后回复 **“继续”**，批准本设计；实现须遵守本文冻结的接口/顺序/门禁，变更先回写修订记录。下一步按门禁写 `test/测试-共享异步任务底座与后台shell.md`，测试方案批准后才可编码。
- **本批目标**：B1 共享异步任务底座（供后台 shell 与后续 subagent 复用/适配）；B2 后台 shell 第一消费者（工具启动即返、可运行、可完成/失败、可取消、可通知/唤醒、可落盘/恢复对账、退出清理），不改前台 `execute_command` 行为，不改 `CLFPluginApi` ABI。
- **不在本批**：完整 UI 活动条/F2/`/tasks`（长期 UI 专题后续实现；本批只提供可映射的只读事实）；完整日志文件与保留期清理（后续可选，不列门槛）；subagent S1 及以后批次、子代理 UI 唤醒；POSIX 从“未验证”升为已验证；远程/跨进程任务与重启后重连旧进程。

---

## 一、总览与不变量

```
父回合（AgentLoop worker；与旧回合同线程）
  │ 模型 tool_call: run_command_background({command,cwd?})
  │ handler（宿主管辖工具，不经过 tools.command 插件）
  │   → CLFBackgroundShellManager::launch
  │       → CLFAsyncTaskManager::launch：准入/分配 job-xxxxxxxx/寄存任务
  │       → 写 background_job_launch 行到启动时父会话文件（无文件跳过）
  │       → 起受管 worker 线程（不 detach；线程体只调用已有 CLFProcessRunner::run）
  │  → 立即返回 {"success":true,"taskId":"job-…","content":"…"}
  ▼
父回合继续/结束
  │
  │  worker 线程：CLFProcessRunner::run(spec, isCancelled=ctx.cancelRequested)
  │    → stdout/stderr 限额、Job Object 杀树、超时/取消已有语义
  │    → 包装 CLFBackgroundShellResult → ctx.finish(status, detail, result)
  │         → CAS 终态 → 写 background_job_finish 行（同一父文件）→ 入完成队列 → sleep 外 wake()
  ▼
UI 主线程 / Repl
  ├─ 50ms 定时器 / onIdle / Event::Custom：若 wakePending 且 !busy 且 !confirm → poll
  ├─ takeCompletions()：格式化为 CLFBackgroundJobNotice，入 pending/inflight
  ├─ autoWake 开 → 合成回合（m_text 空，m_jobNotices=…）→ runTurnEx → 已提交即丢弃
  ├─ autoWake 关 → 打印完成摘要行，pending 排队到下次用户输入
  └─ /background list|kill|on|off；/clear、/resume、/exit 清队列/级联取消
```

**硬不变量**：

1. **启动不阻塞**：`launch` 只做校验、登记、落 launch 行、起线程，不等待进程结束；父工具 handler 不 sleep/不轮询。
2. **后台线程零父总线 publish、零父 `m_context`/`m_output` 写入**。唯一跨线程通知是底座 wake 回调（只做原子 latch + `PostEvent` 类线程安全动作）；完成内容走主线程 drain。
3. **终态恰一次**：`Running → Completed | Failed | Cancelled`；`cancel()` 与自然完成竞争以底座互斥状态为唯一裁判。用户取消（`Cancelled`）不入完成队列、不自动唤醒；`Completed/Failed` 入队一次。
4. **先落盘、后通知**：每个可入队终态先同步调用持久化 finish 钩子，成功/失败均继续（仅 warn），之后才入完成队列并调用 wake；不能 wake 后才写。
5. **不改变前台命令**：原 `execute_command`、`tools.command` 插件、sync ABI、`CLFProcessRunner::run` 既有调用语义不变；不改 `src/CLFPluginApi/`。
6. **取消可杀树、退出无孤儿**：复用 `CLFProcessRunner::run` 的 Job Object + `isCancelled` 轮询杀树；取消/析构/退出都等 worker join。
7. **不丢唤醒**：完成入队即设置 wake；busy/确认期只置 latch；`setOnIdle` + 50ms 定时器兜底；不依赖可能被 busy 吞掉的唯一 `Custom`。

---

## 二、B1 共享异步任务底座（`clf_core`）

新文件：`src/CLFCore/CLFAsyncTaskManager.hpp/.cpp`（只依赖 std + 既有 core logger；不依赖 tools/TUI/插件）。

### 2.1 公共数据类型（`CLF::CLFCore`）

```cpp
enum class CLFAsyncTaskStatus { Running, Completed, Failed, Cancelled };

struct CLFAsyncTaskInfo {
    std::string m_taskId;                 // 调用方前缀 + "-" + 8 位随机小写 hex（如 job-3f7a1c09 / sub-…）
    std::string m_kind;                   // "background_command"（subagent 后续用 "subagent"）
    std::string m_label;                  // 展示名（消费者净化/截断，≤40 码点）
    CLFAsyncTaskStatus m_status = CLFAsyncTaskStatus::Running;
    std::chrono::steady_clock::time_point m_startedAt{};
    std::chrono::steady_clock::time_point m_endedAt{};  // 仅终态有意义；映射 UI endedAt
    long long m_durationMs = 0;           // 仅终态有意义（steady 墙钟差）
    std::string m_detail;                 // 终态摘要："exit 0" / "timeout after 30s" / "cancelled(kill)" 等
};

class CLFAsyncTaskResult {                 // 消费者结果载荷基类（进程内多态，不跨 DLL）
public:
    virtual ~CLFAsyncTaskResult() = default;
};

struct CLFAsyncTaskCompletion {
    CLFAsyncTaskInfo m_info;
    std::shared_ptr<const CLFAsyncTaskResult> m_result;  // 可空（仅元数据任务）
};
```

`CLFAsyncTaskStatus` 字符串映射（供 UI/持久化/命令）：`running/completed/failed/cancelled`；提供纯函数 `to_string`/`from_string`（未知→拒绝/记录）。

### 2.2 `CLFAsyncTaskManager` API（冻结语义；实现可加私有字段）

```cpp
struct CLFAsyncTaskSpec {
    std::string m_kind;
    std::string m_label;
    std::string m_idPrefix = "job";
    std::function<void(CLFAsyncTaskContext&)> m_work;   // 在受管 worker 线程执行；必须最终 finish
    std::function<void(const CLFAsyncTaskInfo&)> m_onLaunched;   // 起线程前同步（落 launch）
    std::function<void(const CLFAsyncTaskInfo&, const CLFAsyncTaskResult*)> m_onTerminal; // 终态落盘，先于入队/唤醒
};

class CLFAsyncTaskContext {
public:
    const std::string& taskId() const;
    bool cancelRequested() const;          // atomic 读；ProcessRunner::isCancelled 轮询它
    std::string cancelSource() const;      // "kill"/"clear"/"resume"/"exit"/""；锁内 copy
    void setCancelHandler(std::function<void()> handler);  // 可选；若已请求取消立即锁外调用
    // CAS：仅 Running 可成功；若此前已 cancelRequested 则终态强制 Cancelled；
    // status 传 Running 无效（返回 false）。Cancelled 不入完成队列；Completed/Failed 入队一次。
    // 内部：锁内 Running→Finishing（预留终态、算 info 快照）→ 解锁调 m_onTerminal
    //      → 锁内公开终态/入队取 wake → 解锁唤醒。
    bool finish(CLFAsyncTaskStatus status, std::string detail,
                std::shared_ptr<const CLFAsyncTaskResult> result = {});
};

class CLFAsyncTaskManager {
public:
    explicit CLFAsyncTaskManager(std::size_t maxActive = 4);
    ~CLFAsyncTaskManager();                // cancelAll("exit") + join 全部；幂等
    CLFAsyncTaskManager(const CLFAsyncTaskManager&) = delete;

    bool launch(const CLFAsyncTaskSpec& spec, std::string& outTaskId, std::string& outError);
    std::vector<CLFAsyncTaskCompletion> takeCompletions();   // 只搬队列；绝不 join
    bool hasCompletions() const;
    std::vector<CLFAsyncTaskInfo> listTasks() const;         // 仅非终态（Running/Finishing，对外仍显示 Running）
    int  activeCount() const;              // 仅未终态：Running + Finishing 预留
    bool hasPendingWork() const;           // activeCount()>0 || hasCompletions()
    void waitForIdle();                    // activeCount()==0；每 5s 记一次等待日志
    bool cancel(const std::string& taskId, const char* source = "kill");
    int  cancelAll(const char* source = "kill");             // 返回本次新请求取消的任务数
    void cancelAllAndJoin(const char* source = "kill");      // 取消后锁外 join 全部受管线程（>3s warn 仍等）
    void discardCompletions();             // /clear/resume 清待通知（不清活跃任务）
    void setWakeCallback(std::function<void()> cb);          // 可空；锁内 copy、锁外调用、异常隔离
    void setMaxActive(std::size_t n);      // 0 视为 1；运行中变更只影响后续 launch
};
```

**实现要点**

- **ID**：`<prefix>-` + 8 hex（4 字节随机+同 manager 活跃/已登记碰撞重试；前缀净化仅 `[a-z0-9_]`）。ID 仅进程内唯一；重启不要求与旧记录可再关联（持久化对账按同会话文件 taskId）。
- **launch 流程**：先 `reapFinished()`（锁外 join `done==true` 的旧线程，防泄露；不 join 刚入队未收尾的活跃任务），锁内检查 `activeCount()<maxActive`、检查/分配唯一 id、创建 Task 与 Context 入表；解锁后调用 `m_onLaunched`（异常仅 warn，失败不撤销启动）；再起 `std::thread`。起线程失败：回滚登记/标终态并返回 false（不留下幽灵）。
- **worker 包装**：`try { spec.m_work(ctx); } catch (std::exception& e) { ctx.finish(Failed, "exception: "+e.what(), {}); } catch (...) { ... }`；若 work 正常返回但从未 finish，包装补 `ctx.finish(Failed, "task ended without terminal state", {})`。随后置 `m_done=true` 并 cv 通知（**最后一步**）。
- **finish 顺序**：锁内把 Running 预留为 Finishing（算终态 info 快照；对外仍表现为 Running/计 active，`hasPendingWork` 不会在落盘期间误报空闲）→ 解锁调用 `m_onTerminal`（持久化 I/O 不持锁）→ 锁内公开终态、入队、取 wake → 解锁唤醒。若 `cancelRequested` 已置或 cancel 抢先，预留的终态强制 Cancelled 且只此一次；一旦进入 Finishing/终态，后到 `cancel` 返回 false。`finish(Cancelled)`/取消不入队不 wake，但 **是否写 finish 行由调用 m_onTerminal 决定**（后台 shell 会写 `cancelled` 行）。`m_durationMs` 在预留终态时算一次。`m_onTerminal` 钩子内不得再调用本 manager（设计约束；shell 钩子只写 jsonl/warn）。
- **cancel**：锁内找 Task；若不存在/Finishing/已终态返回 false；若 `cancelRequested` 已为 true 返回 false（幂等）；否则置 flag + source、复制 handler；解锁后锁外调用 handler（异常隔离）；不 join。真正状态转换由 worker 观察旗标后 `finish(Cancelled)` 或被 finish 规则降级；因此 `cancel()` 成功表示“已受理取消请求”，不是已终止。`cancelAll` 快照 id 后逐个调用。
- **cancelAllAndJoin / 析构**：不可在 manager 的 worker 线程内调用（自 join 死锁，文档+断言/日志警告）；先取消全部（新请求设置旗标），快照所有 Task 的线程（含刚完成/Finishing 的），锁外逐个 join；join 完成后锁内清表与完成队列（含未取完成）。等待每 3s 日志；安全优先继续等。析构幂等。
- **takeCompletions**：锁内 swap 到局部 vector 返回，不 join、不阻塞；调用方可在返回后安全使用 `shared_ptr<const result>`。
- **reapFinished**：launch 入口与析构调用；只 join `m_done==true` 的线程，锁外 join 后锁内移除已 join 的终态 Task。不能在 `takeCompletions` 里 join（W10/H10 同类要求）。
- **wake**：`finish` 入队后锁内拷贝 callback；解锁后调用。回调异常 `catch(...)` 记 warn，不能杀死 worker。取消/丢弃不唤醒。`discardCompletions` 不调用 wake。
- **可测试性**：所有竞争都由 mutex+CAS 保护；可注入 `m_onLaunched/m_onTerminal` 用条件变量阻塞以确定性验证“先落盘后入队/wake”；worker 可用 sleep/条件变量 fake `CLFAsyncTaskResult` 子类；无需真实时钟做状态机测试（时长仅断言 ≥0/单调）。

**对 subagent 的三条硬需求**：① wake callback 任意 worker 线程、锁外调用（满足）；② 终态先落盘再入队/唤醒（`m_onTerminal` 顺序，满足）；③ `activeCount()` 供 quiesce（满足）。subagent S1 可派生 `CLFSubagentCompletion : CLFAsyncTaskResult` 或做薄适配，不在本批实现。

---

## 三、B2 后台 shell（第一消费者）

### 3.1 `CLFBackgroundShellManager`（`clf_core`，新文件 `CLFBackgroundShellManager.hpp/.cpp`）

- 内部**组合** `CLFAsyncTaskManager m_tasks`（不继承、不复制其状态机）。kind 固定 `"background_command"`，id 前缀 `"job"`。
- 构造参数 `CLFBackgroundShellOptions`（由 `CLFAgentConfig` 派生，见 §七）；提供 `setSessionFileGetter(std::function<std::string()>)`（main 在 agent 构造后延迟绑定，同 subagent 延迟绑定模式）；可注入 runner 以便确定性测试（默认 `CLFProcessRunner::run`；见 §九）。

```cpp
struct CLFBackgroundShellOptions {
    std::size_t m_maxActive = 4;             // clamp [1,16]
    bool        m_autoWake = true;
    int         m_maxRuntimeSec = 0;         // 0 = 不自动超时；1..3600（runner 硬顶）
    std::size_t m_maxOutputBytes = 256*1024; // 每流（stdout/stderr）上限；clamp [4KiB,1MiB]
    std::size_t m_noticeMaxChars = 4000;     // 通知正文裁剪上限
};

struct CLFBackgroundShellResult final : CLFAsyncTaskResult {
    std::string m_command;                   // 仅内存，不整段写 finish 行
    std::string m_cwd;
    int         m_exitCode = -1;
    bool        m_timedOut = false;
    bool        m_interrupted = false;       // runner 报的中断；终态以 base cancel 为准
    bool        m_launchFailed = false;
    bool        m_truncated = false;
    std::string m_errorKind;
    std::string m_stdout;
    std::string m_stderr;
};

struct CLFBackgroundShellCompletion {
    CLFAsyncTaskInfo m_info;
    std::shared_ptr<const CLFBackgroundShellResult> m_result;  // 可空（内部异常兜底）
};

class CLFBackgroundShellManager {
public:
    explicit CLFBackgroundShellManager(const CLFBackgroundShellOptions& options = {});
    ~CLFBackgroundShellManager();            // 取消所有并 join（幂等）
    bool launch(const std::string& command, const std::string& cwdUtf8,
                std::string& outTaskId, std::string& outError);
    std::vector<CLFBackgroundShellCompletion> takeCompletions();
    std::vector<CLFAsyncTaskInfo> listTasks() const;
    int activeCount() const;
    bool hasPendingWork() const;
    bool hasCompletions() const;
    void waitForIdle();
    bool cancel(const std::string& taskId, const char* source = "kill");
    int cancelAll(const char* source = "kill");
    void cancelAllAndJoin(const char* source = "kill");
    void discardCompletions();
    void setWakeCallback(std::function<void()> cb);
    void setAutoWake(bool on); bool autoWake() const;
    void setSessionFileGetter(std::function<std::string()> getter);
    std::vector<CLFBackgroundJobNotice> reconcileSession(const std::string& sessionFile); // §六
    std::vector<CLFBackgroundJobNotice> takeRecoveredNotices(); // /resume 后 Repl 取走提交对账结果
};
```

**launch（同步，快）**：

1. 校验 `command` 非空/非纯空白、cwd（若非空）由工具层已用 `isWithinWorkspaceOf` 校验（manager 再防御性拒绝绝对路径越界由工具层负责；`cwd` 为空=继承当前 cwd）。`label` 由 `makeBackgroundJobLabel(command)` 纯函数：折叠控制符/换行为空格、去首尾空白、UTF-8 安全截断 ≤40 码点，空则 `"command"`。
2. 捕获 `parentFile = sessionFileGetter ? sessionFileGetter() : ""`（之后 `/clear`/`/resume` 换文件不影响本任务 finish 行写向：始终写启动时文件）。若为空则跳过 launch/finish 落盘，仅内存任务。
3. 组 `CLFExecSpec`：`m_command=command`、`m_cwdUtf8=cwd`、`m_timeoutSec=options.m_maxRuntimeSec>0 ? min(val,kHardTimeoutCapSec) : 1（占位）`；**新增 `CLFExecSpec::m_noTimeout`（末尾 bool 默认 false）**；仅当 `m_maxRuntimeSec==0` 时 `m_noTimeout=true`，`ProcessRunner::run` 据此跳过 deadline 检查（旧调用默认 false 完全不变）。`m_maxOutputBytes=options.m_maxOutputBytes`。
4. 通过 `CLFAsyncTaskSpec` 提交 base：`m_work` 捕获 spec 值拷贝；`m_onLaunched` 落 launch 行（parentFile 非空时才写，带 taskId/label/command/cwd/ts）；`m_onTerminal` 落 finish 行（parentFile 非空才写，见 §六）。
5. **worker work**：
   ```cpp
   auto r = runner(spec, [&ctx]{ return ctx.cancelRequested(); }); // 默认 CLFProcessRunner::run
   auto result = make_shared<CLFBackgroundShellResult>(); ...填 r/command/cwd...
   auto status = r.m_interrupted || ctx.cancelRequested() ? Cancelled
               : (r.m_launchFailed || r.m_timedOut)        ? Failed
               : Completed;
   std::string detail = status==Cancelled ? "cancelled(" + ctx.cancelSource() + ")"
                       : status==Completed ? "exit " + std::to_string(r.m_exitCode)
                       : (r.m_timedOut ? "timeout after " + N + "s" : (r.m_errorKind.empty() ? "failed" : r.m_errorKind));
   ctx.finish(status, detail, result);
   ```
   精确映射：`m_interrupted || ctx.cancelRequested()` → **Cancelled**；`m_timedOut`/`m_launchFailed` → **Failed**；其余正常返回（含任意退出码、包括 grep 的 1）→ **Completed**，detail 带 exit code，结果带 `m_exitCode/m_errorKind`。`m_errorKind` 的 `not_found/permission`（cmd 自身报错）不擅自升级为 Failed；由通知中的 exitCode/errorKind 告知模型。内部异常在 base 包装成 Failed（detail `exception: …`，无 result），同样入队/落盘。
6. 准入失败（`activeCount>=maxActive`）返回 false，`outError="后台任务已达并发上限（N）"`；ID/线程创建失败返回可读错误。只有 `launch` 成功才返回 taskId。

**取完成**：`takeCompletions()` 调 base 取通用 completion 后 `static_pointer_cast<const CLFBackgroundShellResult>` 包装；结果为空也保留完成（Failed detail）。**完成对象会保留 `m_command`/stdout/stderr（有界）直到被取走**；`discardCompletions()` 释放它们。

**autoWake 默认**：`options.m_autoWake`（config `agent.background_command_auto_wake`，默认 true）；`/background on|off` 仅改运行时 manager 值，不写配置（与 `/vision`/`/computer` 临时开关模式一致）。

### 3.2 工具 `run_command_background`（宿主管辖内建，新 `src/CLFTools/CLFBackgroundShellTool.hpp/.cpp`）

- `registerBackgroundShellTools(CLFAgentLoop& agent, CLFBackgroundShellManager* manager)`：manager 非空才注册**恰好一个**宿主工具，不改 `registerBuiltinTools` 旧签名/旧工具集合。
- `CLFTool`：`m_name="run_command_background"`，`m_risk=CLFToolRisk::Command`，`m_concludesTurn=false`，`m_isConcurrencySafe=nullptr`（独占 fail-closed，避免与写工具/并行确认竞态）。
- schema：
  ```json
  {"type":"object","properties":{
     "command":{"type":"string","description":"要后台执行的 Shell 命令（立即返回 job id，不等待结束）"},
     "cwd":{"type":"string","description":"工作目录（须位于工作区内），省略则用当前目录"}},
   "required":["command"],"additionalProperties":false}
  ```
- 描述明确：适用于 dev server/watch/长构建等；短命令且立刻要结果继续用 `execute_command`；启动后返回 `taskId`，不要轮询、不要重复启动同一命令；结束/失败默认自动通知；可用 `/background kill <id|all>` 取消；并发上限由配置。
- handler（运行在父工具 worker，很快返回）：
  1. 解析 args；非法 JSON/缺 command/command 非字符串/空或纯空白/cwd 非字符串 → `{"success":false,"error":"..."}`；未知字段拒绝（schema additionalProperties false 对齐）。
  2. cwd 非空：复用 `CLFTextUtil::isWithinWorkspaceOf(std::filesystem::current_path().u8string(), cwd, err)`；越界→ `{"success":false,"error":"cwd 无效：..."}`。
  3. `manager->launch(command,cwd,id,err)`；失败→ `{"success":false,"error":err}`；成功→
     `{"success":true,"taskId":"job-xxxxxxxx","content":"started background command job-xxxxxxxx (label)"}`。
  4. 安全：`CLFToolExecutor` 原有 Command 风险分支（`CLFSecurityPolicy` / 确认 / 危险命令检测）先于 handler，**本工具不绕过任何门**；Analyze 模式 blocked，写/命令模式确认后才启动；拒绝不留下 task 文件/线程。参数 cwd 边界同前台 `execute_command`。
- main：仅在交互模式装配 manager 并注册工具（非交互暂不注册，见 §九 说明——S4b 统一无头 drain 前避免启了后台却无人接收结果）。

---

## 四、通知、唤醒与 Repl 接入（B2 产品闭环）

### 4.1 通知类型（最小追加，保留 S0 旧字段）

在 `CLFTypes/CLFTypes.hpp` 末尾追加（不改 `CLFSubagentNotice`）：

```cpp
struct CLFBackgroundJobNotice {
    std::string m_taskId;    // "job-3f7a1c09"
    std::string m_text;      // 注入模型的完整通知文本
};
```

- `CLFTurnInput` 末尾追加 `std::vector<CLFBackgroundJobNotice> m_jobNotices;`；旧 `{text,{}}` 聚合与 `CLFSubagentNotice` 语义不变。
- `CLFAgentEvent` 末尾追加 `std::vector<CLFCore::CLFBackgroundJobNotice> m_jobNotices;`（`TurnStarted` 携带本回合注入的后台通知）。
- `prepareTurn`：先 subagent notices（`subtype="subagent-notice"`），再 job notices（`subtype="background-job-notice"`, `taskId=job id`）进 context，再非空用户文本；`m_turnInputCommitted=true` 位置不变；空文本合成回合无空 user。
- Writer：`TurnStarted` 无条件清 `m_jobNotices` 并记入；turn 行先写 subagent notices、再 job notices、再 user；均为 role=`user` + `subtype` + `taskId`（codec 已支持这两个字段）。`Interrupted && !inputCommitted` 不写行（同时清 job notices）；`TurnFailed` 逻辑不变。
- Replayer：turn 行消息解析出 `subtype=="background-job-notice"` 时 `HistoryUser.m_origin` 填该 subtype（顺带支持 `subagent-notice` 的通用 `m_origin` 读取）；`CLFTerminalEventAdapter` 对背景通知历史行渲染为 `⤷ 后台任务通知（历史）` 弱化行，不当用户发言。摘要/标题跳过通知的完整规则仍归 subagent S3，本批不宣称完成。

**通知文本**（`formatBackgroundJobNotice(completion, maxChars)` 纯函数，测试钉死）：

```
[系统通知] 后台命令任务结果（不是用户发言）
<task-notification id="job-xxxxxxxx" kind="background_command" label="…" status="completed" exit_code="0" duration="1.2s" truncated="false">
[stdout 有界摘要]
[stderr 有界摘要]
</task-notification>
```

- `status`：Completed→`completed`、Failed→`failed`（无 exit_code 可省略）、Cancelled 不通知；输出合并顺序 stdout 后 stderr，标注通道。异常 Failed 的正文写 `detail`。
- 摘要限额：每流已按 runner 限额；通知正文按 `m_noticeMaxChars`（默认 4000，UTF-8 安全）取头 60% + `\n…（输出已截断）…\n` + 尾 40%；`truncated` 属性若任一被截断。空输出也至少生成含状态/exitCode/duration 的通知。
- `CLFBackgroundShellManager` 提供便捷 `format...`; Repl 只消费 notice，不自行从命令文本猜状态。

### 4.2 Repl 状态机与唤醒接线（借鉴已批准 subagent S4 口径，仅后台 shell）

- `CLFRepl` 构造末尾可选参数 `CLFCore::CLFBackgroundShellManager* backgroundShell = nullptr`（默认 nullptr；旧调用不变）。`main` 交互模式传入；工具注册与 Repl 共享同一 manager。
- Repl 私有状态（`m_bgMutex` 保护）：`m_bgPending`（已完成待注入）、`m_bgInFlight`（已入某合成回合未确认提交）、`std::atomic<bool> m_bgWakePending{false}`、`int m_bgRetryCount`。`CLFAsyncSubmit` 增 `setOnIdle(std::function<void()>)`：在 worker 将 `m_submitting=false` **之后**调用（异常隔离）；为后续 S4 复用。
- `CLFRepl::run()`：screen 建立后 `manager->setWakeCallback([this,&screen]{ m_bgWakePending=true; screen.PostEvent(Event::Custom); })`；定义待泵条件 `bgNeedsPump = m_bgWakePending || manager->hasPendingWork() || (manager->autoWake() && !m_bgPending.empty())`（autoWake 关时 pending 不触发轮询）。`asyncSubmit.setOnIdle([this,&screen]{ if (bgNeedsPump()) screen.PostEvent(Event::Custom); })`；既有 50ms `dragScrollTimer` 回调在 drag tick 之外，若 `bgNeedsPump()` 也 `PostEvent(Custom)` 兜底。Loop 返回后顺序：`manager->setWakeCallback(nullptr)` → `asyncSubmit.join()` → `manager->cancelAllAndJoin("exit")` → 清 Repl pending/inflight → 清 screen。
- `CLFInputHandler::handle`：**只在 `e == ftxui::Event::Custom`** 时（确认栏分支之前），若 `!asyncSubmit.busy()` 且非 confirm 激活，调用 `m_repl.pollBackgroundWake(asyncSubmit)` 并返回（该事件只做唤醒处理；无待唤醒也安全）。普通按键（Return/Ctrl+D/粘贴）不触发 poll：它们走原 `doSubmit` → `repl.submit(text)`，由 `submit` 把 pending 后台通知随用户文本同回合注入——不吞用户输入，也不因恰有后台完成而启动两个回合。确认栏激活时不 poll（该事件被确认分支忽略，latch 保留）。
- `pollBackgroundWake`：
  0. 只在调用方已确认 idle 且无确认条时进入；若被误调为 busy 直接返回 false（不 drain、不清 latch）。
  1. 从 manager `takeCompletions()` 取全部 → 生成 `CLFBackgroundJobNotice` 追加 `m_bgPending`。`m_bgWakePending=false`。
  2. 若 `m_bgWakePending` 为 false 且 `m_bgPending` 为空 → 返回 false（无唤醒）。否则继续。
  3. `manager->autoWake()==false`：对**新取到**的 notices 各打印一行摘要 `⤷ 后台任务 <label/id> <已完成|失败>（结果将在下次输入时提供）`（从 completion info 生成），保留 pending；不启动回合。
  4. `autoWake()==true` 且 pending 非空：把 pending 全部 move 到 inflight，构造 `CLFTurnInput{ m_text="", m_jobNotices=inflight }` 值捕获进 `asyncSubmit.launch([this,input=move(in)]{ submitBackgroundTurn(input); })`；一次回合注入全部。无 pending 返回 false。
- `submitBackgroundTurn(input)`（运行于 asyncSubmit worker，不经过 InputHandler echo/commands）：
  - 不打印 `❯` 用户回显；若 `m_agent.getActiveSessionFile().empty()` 才 `beginTurnSession("后台任务")`（合成回合不重置已有会话 todo 面板，同 subagent S4 UX 修正）。
  - `CLFTurnOutcome o = m_agent.runTurnEx(input)`；若 `o.m_inputCommitted` 为 true → 从 inflight 丢弃（turn 行即交付事实）；否则（摘要期/预取消未提交）→ 把 inflight 移回 pending 头部，重试最多 2 次后 warn 丢弃（防死循环），并重新置 wake/latch 以在下一轮处理。若 autoWake 已关闭，留 pending。
  - 用 `replTurnOutputText(o, stream)` 规则打印最终输出（与普通回合相同，不重复打印通知全文）；`m_bgInFlight` 清空。回合结束后 onIdle 检查 pending。
- 普通 `submit(input)`：命令分支不消费 pending（`/background list` 等只读）。AI 分支构造 `CLFTurnInput in; in.m_text=input;` 并把当前 `m_bgPending` move 到 `m_bgInFlight` 放进 `in.m_jobNotices`（仅当 autoWake 关/忙碌遗留的核心路径；若 autoWake 开且 idle，poll 已先启动合成回合），然后 `runTurnEx(in)`；回合后按 `m_inputCommitted` 同规则清 inflight 或退回 pending。普通文本与通知同回合时 `prepareTurn` 保证通知先于用户文本注入。
- 确认条激活期：不 poll/不启动合成回合；后台完成只入队；确认结束后 `onIdle`/50ms 定时器发 Custom 再处理。ESC 父中断不取消后台任务。

### 4.3 `/background` 管理命令

`CLFCommandDispatcher` 增可选 `CLFBackgroundShellManager*`（`setBackgroundShellManager`/getter；构造可选参数默认 null，旧测试零改动）。`CLFCommands.cpp` 注册 `/background`：

- `/background` 或 `/background list`：列出 `manager->listTasks()` 活跃项：`▶ job-xxxxxxxx · <label> · Running · <N>s`（时长=now-startedAt）；空→`没有正在运行的后台任务`；不打印 stdout/command 正文。
- `/background on|off`：`setAutoWake`；输出当前状态；若 on 且有 pending，`bgNeedsPump()` 变为 true，下一 50ms 定时器发 Custom 即唤醒。
- `/background kill <id>`：`cancel(id,"kill")`，成功→`已请求取消 && job id（进程树将被终止）`；未知/已结束→提示。`/background kill all` → `cancelAll("kill")` 输出数量。取消为异步受理，不打印“已终止”直到终态；用户取消不入完成队列、不自动唤醒（完成摘要可下一轮 `/background` 查看活跃为空）。
- 非法参数/未知子命令→用法提示不改状态。`/help` 由命令注册表自动带出说明。
- `/clear`：`cancelAllAndJoin("clear")`（等 worker 退出后再清队列，防 Finishing 的旧完成在清队列后晚到新会话）+ 清 Repl pending/inflight；然后原 `agent.closeSessionAndReset()`。`/resume <n>`：先 `cancelAllAndJoin("resume")` + 清 Repl pending；成功后 `restoreSession`→replay→`manager->reconcileSession(target)` 得 deferred notices（命令把结果暂存到 manager 的 `takeRecoveredNotices()` 队列）；Repl 在 `dispatcher->handle` 返回后取走入 `m_bgPending` 并打印摘要（不自动唤醒，下次用户输入注入）；`/resume` 无参数列表不取消。`/exit`：先 `cancelAllAndJoin("exit")` + 清 pending，再原 `agent.setActiveSessionFile("")` 和退出（`Repl::run` 返回后的 cancelAllAndJoin 幂等兜底）。具体：dispatcher 缓存 manager 指针，Repl 在 `submit` 对已处理命令为 `/clear`、`/exit` 或成功的带参 `/resume` 调 `clearBackgroundQueues()`；若无 manager 则所有旧行为逐字不变。

---

## 五、命令执行器的小扩展（不改旧行为）

- `CLFExecSpec` 末尾追加 `bool m_noTimeout=false;`（旧聚合初始化不传该字段仍默认 false）。`CLFProcessRunner::run` 仅当 `m_noTimeout==false` 时使用现有 deadline 超时检查；`m_noTimeout==true` 时无 deadline（仍每 50ms 轮询取消、进程退出、读管道）。前台 `execute_command` 从不设置 true → 旧超时测试/行为逐字不变。
- `CLFBackgroundShellManager` 默认 runner 注入签名：
  `using CLFBackgroundRunner = std::function<CLFExecResult(const CLFExecSpec&, const std::function<bool()>&)>;`
  默认 `[](spec,c){ return CLFProcessRunner::run(spec,c); }`；options/构造可选注入 fake（测试用，不暴露到插件 ABI）。这样 `qa_CLFBackgroundShell` 可无真实等待地测状态映射/输出/超时/取消；另设真进程用例验证真实 Job 杀树/cancel/exit。
- 不改 `CLFProcessRunner` 的 Job/输出限额/UTF-8 归一/退出码逻辑；后台复用同一实现（不复制第二套杀树代码）。POSIX 行为沿用“未验证”，相关用例标 Windows 限定/如实标注。

---

## 六、落盘、对账与恢复

### 6.1 JSONL 行类型（父会话文件追加；不改旧行）

`CLFMessageCodec::JsonlType` 追加常量：

- `kBackgroundJobLaunch = "background_job_launch"`：
  `{"type":"background_job_launch","ts":"…","taskId":"job-…","label":"…","command":"<原命令>","cwd":"<canonical or empty>"}`（command/cwd 与 tool 调用已落盘的风险口径一致；无密钥额外扩写）
- `kBackgroundJobFinish = "background_job_finish"`：
  `{"type":"background_job_finish","ts":"…","taskId":"job-…","status":"completed|failed|cancelled","exitCode":0,"durationMs":1234,"detail":"exit 0"}`（exitCode 无则省略/`-1`；**不落 stdout/stderr 全文**，避免大输出撑爆 jsonl；通知正文仍由内存结果生成，重启后未送达的结果只能给不可恢复提示）。

Codec 加纯函数 `serializeBackgroundJobLaunchLine(...)` / `serializeBackgroundJobFinishLine(...)`（或放在 `CLFBackgroundShellManager` 内部 helper + 通过 `CLFSessionManager` 现有静态 append 写）。`CLFSessionManager` 在 append 系列加静态锁的 `appendBackgroundJobLaunch/Finish`（与 appendTurn 共用 `appendMutex` 防 `/resume` copyLines 撕裂——resume 复制时锁同锁）。`loadJsonl` 对未知 type 已静默跳过；新增解析由 manager `reconcileSession` 直接逐行读，不改 `CLFMessageCodec::parseTurnLine` 旧逻辑；文件损坏/半行 catch 跳过。

### 6.2 写入顺序

`CLFAsyncTaskSpec::m_onLaunched`（worker 起前，同步）→ 仅路径非空时 append launch 行；失败 warn 不取消任务。`m_onTerminal` 在 ctx.finish 内先于入队/唤醒调用，仅路径非空时 append finish 行（含 Cancelled；同一 taskId 至多一条，由 base 终态 CAS 保证）；写失败 warn，不影响终态入队/唤醒。`/clear` 后新文件不影响旧任务：finish 始终写 launch 时捕获的 parentFile（即使该文件已不是 active）。

### 6.3 `reconcileSession(sessionFile)`（`/resume` 成功后调用；只读不执行）

逐行扫描三类：`background_job_launch`、`background_job_finish`、`turn.messages[]` 中 `subtype=="background-job-notice"` 的 `taskId`（= 已交付）。规则：

| 组合 | 返回通知（deferred，不自动唤醒） |
|---|---|
| launch，无 finish，未交付 | `status="interrupted"` 文本：`后台任务 <label>（job-…）运行期中断，结果不可信。` |
| launch + finish(completed/failed)，未交付 | 用 finish 的 exitCode/detail 生成终态通知：`后台任务 <label>（job-…）已结束但结果未送达（exit N）；输出不可恢复。`（completed/failed 状态保留；详细 stdout 不恢复） |
| launch + finish(cancelled)，未交付 | **静默**（不返回） |
| 有对应 taskId 的已交付 turn 通知 | 静默（resume 两次不重复） |
| finish 无 launch / 坏行 / 未知 status | warn + 忽略该条，继续扫描 |
| 同 taskId 多条 finish | 取最后一条（确定行为；损坏文件才可能发生） |

- 返回 `std::vector<CLFBackgroundJobNotice>`；`CLFRepl` 在 `/resume` 成功后把它们加入 `m_bgPending`（deferred）并输出摘要行 `⤷ 后台任务通知：…`，**不触发自动唤醒**；下次用户输入随 `CLFTurnInput.m_jobNotices` 注入并写 turn 行；之后再次 resume 扫描到已交付→不重复。
- 重启后不重新附着旧进程；Windows Job `KILL_ON_JOB_CLOSE` 随宿主关闭清理（POSIX 未验证）。不声称能恢复旧 stdout/stderr 全文。

---

## 七、配置键（`agent` 段，末尾默认安全）

| 键 | 类型 | 默认 | 校验/语义 |
|---|---|---|---|
| `background_command_max_active` | int | 4 | clamp [1,16]；并发活跃后台 shell 上限，超过 launch 返回错误（不影响前台命令） |
| `background_command_auto_wake` | bool | true | 初始自动唤醒开关（manager options）；`/background on/off` 仅会话运行时改 |
| `background_command_max_runtime_sec` | int | 0 | 0=不自动超时（m_noTimeout=true）；1..3600（超出按 runner 硬顶）；超时→Failed detail `timeout after Ns`，杀树 |
| `background_command_max_output_bytes` | int | 262144 | clamp [4096,1048576]；每流 stdout/stderr 限额，传给 `CLFExecSpec.m_maxOutputBytes` |
| `background_command_result_max_chars` | int | 4000 | clamp [256,32768]；通知正文头尾裁剪上限（`CLFBackgroundShellOptions.m_noticeMaxChars`） |

- `CLFAgentConfig` 末尾追加对应字段（bool/int 默认值同上）；`CLFConfigLoader` 表新增 5 项；类型不符沿用现有 loader 忽略并 warn 口径。模板 `config/agent_settings.json` 加默认值；`config/README.md` 解释语义/默认/禁用自动唤醒；`CHANGELOG.md` 未发布段说明工具/命令。`VERSION` 不升。
- 不新增 `--flag`；无后台工具/配置时旧行为不变。默认不自动继承 `command_default_timeout_sec/command_max_timeout_sec`。

---

## 八、文件与装配清单

**新增**
- `src/CLFCore/CLFAsyncTaskManager.hpp/.cpp` — B1 底座。
- `src/CLFCore/CLFBackgroundShellManager.hpp/.cpp` — B2 manager / 结果 / notice 格式化 / reconcile。
- `src/CLFTools/CLFBackgroundShellTool.hpp/.cpp` — 宿主 `run_command_background` 注册与 handler。
- `src/test/qa_CLFAsyncTaskManager.cpp`、`src/test/qa_CLFBackgroundShell.cpp` — 新测试 target（注册 `src/test/CMakeLists.txt`；后者需 HTTP? 无，只需 clf_core/tools/network OpenSSL 依现有惯例）。

**修改（控制面最小）**
- `src/CLFCore/CLFAgentLoop.*`：`CLFTurnInput.m_jobNotices`、`prepareTurn` 注入 `background-job-notice`、`TurnStarted.m_jobNotices`、`emitInterrupted` 已带 `inputCommitted` 不改。
- `src/CLFTypes/CLFTypes.hpp`：config 5 字段、`CLFBackgroundJobNotice`；`CLFProcessRunner.hpp/.cpp`：`m_noTimeout` 末尾字段/仅跳过 deadline。
- `src/CLFTypes/CLFEvents.hpp`：`m_jobNotices` 末尾追加（不改已有枚举值）。
- `src/CLFCore/CLFMessageCodec.*`、`CLFSessionManager.*`：新行类型常量/序列化/append；`CLFSessionWriter.*`：TurnStarted.m_jobNotices 清/存/写 + 未提交清；`CLFSessionReplayer.*`：`HistoryUser.m_origin` 从 subtype 填（通用）。
- `src/CLFTUI/CLFRepl.*`、`CLFInputHandler.cpp`、`CLFAsyncSubmit.*`、`CLFCommands.*`、`CLFCommandDispatcher.*`、`CLFTerminalEventAdapter.cpp`：后台唤醒/pending/命令/历史弱化行。
- `src/main.cpp`：交互模式构造 `std::unique_ptr<CLFBackgroundShellManager>`（声明在 agent/Repl 前，晚于它们析构）→ options 从 config 填 → `setSessionFileGetter([&agent]{return agent.getActiveSessionFile();})` → `registerBackgroundShellTools(agent, manager.get())` → 传 Repl 新可选参数。非交互不注册（等待 S4b）。
- `src/CMakeLists.txt`/`src/test/CMakeLists.txt` 注册新源/新测试；`config/agent_settings.json`、`config/README.md`、`README.md`（工具说明/后台语义）、`CHANGELOG.md`。不改 `CLFPluginApi/`、`CLFPlugins/Command/*`、`CLFProcessRunner` 旧调用行为。
- 文档：`.dsh/PROGRESS.md`/`.dsh/plans/README.md` 状态回写；test 文档随后同主题名 `test/测试-共享异步任务底座与后台shell.md`。

---

## 九、测试缝与验收（完整用例/编号在独立 test 文档；本设计冻结可测边界）

1. **B1 底座（`qa_CLFAsyncTaskManager`，不真实 sleep 过久）**：
   - 启动回执/ID：`job-[0-9a-f]{8}`、kind/label、startedAt；maxActive 拒绝（返回错误含上限）不创建线程；非法 prefix/work 空拒绝；launch 在 work 阻塞时不阻塞（用 cv 让 work 等待，主线程 launch 返回）。
   - 状态：Running→Completed/Failed/Cancelled 恰一次/重复 finish false/未知 id false；work 抛异常→Failed 诊断；work 未 finish→包装 Failed；取消后自然 finish 仍 Cancelled 且不入队不 wake；finish 后再 cancel false；cancel 两次幂等。
   - 队列/唤醒：take 不 join（finish 后 worker 尚在收尾可 take 到）；take 后再次空；hasCompletions/hasPendingWork/waitForIdle（无任务立刻返回；有任务等终态）；activeCount 只 Running；listTasks active only；wake 回调恰一次且锁外（回调内再调用 manager 查询不互锁）、抛异常不杀 worker；setWakeCallback(nullptr) 安全；discardCompletions 清队列不清任务。
   - 顺序：m_onLaunched 在 work 开始前且恰一次；m_onTerminal 在入队/wake 前（用 cv 阻塞钩子证明顺序）；终态钩子抛异常不影响入队/wake。
   - 回收/析构：多任务完成/取消后 destructor join 无线程残留（可用 factory 注入计数）；cancelAllAndJoin 后 active 0/线程退出；析构运行中取消并等；worker 异常隔离。自 join 文档约束。
2. **B2 后台 shell（`qa_CLFBackgroundShell`）**：
   - 纯函数：label 净化/中文截断≤40；notice 格式各状态/exit code/stdout stderr/截断 4000/UTF-8 不劈半/空输出；status/detail 映射。
   - Fake runner（注入）：Completed exit0/非0（grep 1 仍 Completed detail exit 1）、stderr 非空 errorKind；launchFailed→Failed；timedOut→Failed detail timeout；异常→Failed；cancel handler 轮询 ctx 导致中断→Cancelled 不入队；真实耗时用 cv 控制。
   - 真实进程（Windows）：`cmd /c echo ...` 后台启动→launch 快速返回→waitForIdle→take 得到 stdout/exit0；`ping`/sleep 长命令在跑→cancel→终态 Cancelled、进程树/外部句柄退出（Job 树杀测试含孙进程如 cmd /c ...）；`/exit` 取消等价的 manager cancelAllAndJoin 后无运行进程；`maxRuntime` 超时被 Failed/timeout 杀树；大输出截断；并发 maxActive 第 N+1 拒绝。
   - 配置/门：CLFConfigLoader 默认/解析/非法类型；Tool `run_command_background` 仅在注册后可见、风险 Command；Analyze 被 blocked；确认拒绝不启动；cwd 越界/非法 JSON/空命令/未知字段返回错误且无线程/文件；成功回执 JSON taskId/形态；现有 `execute_command`/前台 m_noTimeout=false 旧超时回归全过。
3. **通知/唤醒/落盘**：
   - TurnInput jobNotices 注入顺序/空文本合成无空 user/TurnStarted 一致/请求体不含 subtype/taskId；writer 落库/回读；Recon：launch无finish→interrupted、finish未交付→提示不可恢复且状态、cancelled→静默、已交付→静默、重复resume不重复、坏行忽略；写入顺序 launch→work→finish 先于入队/wake 用 fake hook 测试；同一父文件捕获（active file 改变/清除仍写原文件）；finish 失败仅warn不影响完成。
   - Repl/Input 的纯逻辑尽量抽出（pending 状态机/摘要文本/打印规则），至少单测格式化与状态转换；真实 FTXUI 唤醒/忙态/确认期/autoWake off 人工 smoke 与后续 UI 一起补，不虚报自动覆盖。
4. **回归门**：`cmake --build build --config Debug -j6` exit0；`ctest ... -j6` 全部旧 61 + 新 target 全绿；`CLFCode.exe --version` v0.11.0 exit0；不修改现有测试期望（除必要新增字段/事件默认断言，追加式）。测试执行结果与限制单列报告。

---

## 十、自审要点（待评审）

- **自审记录（2026-12-16，draft 阶段）**：对照已批准分析、subagent S4/D5 语义与现有源码复核，已回写修订：① `finish` 若解锁后才落盘/入队会让 `waitForIdle/hasPendingWork` 短暂误报空闲 → 引入内部 Finishing 预留（对外仍 Running）后再入队；② Repl 若在每个键事件顶部 poll 会吞用户 Return 或与普通提交双回合 → 只在 `Event::Custom` poll，普通按键由 `submit` 把 pending 随用户文本同回合注入；③ autoWake 关→on 时 pending 在 Repl、manager `hasPendingWork` 为 false 会导致永不唤醒 → `bgNeedsPump = wakeLatch || manager.hasPendingWork() || (autoWake && pending非空)` 并让命令处理后由定时器触发；④ dispatcher 不能直接改 Repl 私有队列 → manager `takeRecoveredNotices()` + Repl 在受管命令处理后 `clearBackgroundQueues()`；⑤ UI 合同 endedAt 映射补 `m_endedAt`；⑥ 二次自审发现 `/clear` 若只 `cancelAll` 不 join，正在 Finishing 的旧任务可能在清队列后晚到入队/唤醒新会话 → `/clear` 也改 `cancelAllAndJoin("clear")`，join 完再清表/队列。
- **最大风险**：`CLFProcessRunner::run` 在受管 worker 中长期阻塞 `m_noTimeout=true` 时，取消依赖每 50ms 的 isCancelled 轮询；只要 worker 不进入 sleep 过长就不会卡死退出。Job 句柄生命周期仍在 `run` 栈内，因此绝不能 detach/std::thread 脱离；必须由 base 持有并 join。
- **唤醒竞态**：`takeCompletions` 可在 busy 时由定时器/Input 调用；本设计只在 idle 的 `pollBackgroundWake` 取并转 pending；busy 时 `hasPendingWork` 返回 true，`setOnIdle` + 定时器保证 Custom 再来。latch 清后若 pending 仍在，下次 `hasPendingWork` 仍触发，不丢。
- **字段追加**：`CLFBackgroundJobNotice` 新增；`CLFTurnInput`/`CLFAgentEvent` 只末尾追加；旧 `CLFSubagentNotice`/`events` 数值不动。protobuf-style 不重排。
- **命令测试影响**：`CLFCommandDispatcher` 注册 `/background` 会改变 `/b` 前缀候选/说明总数与 `qa_CLFCommandDispatcher` 硬编码期望；实现时需同步更新这些测试（允许，属新功能预期）并在报告记录；不改变旧命令行为。
- **非目标不做**：`/tasks`、F2 活动面板、UI 状态条不实现；完整日志文件/保留期清理不实现（仅文档声明扩展点）；非交互 `--prompt` 无需后台工具（S4b 再统一）；不触碰 CUA/插件/ABI。
- **待用户批准**：本设计在获批前不写测试方案、不写实现代码。批准后进入 `test/测试-共享异步任务底座与后台shell.md` 的编写与评审。
