状态：已批准

# 设计补充（已批准）— subagent 只读进度观测与类型化完成通知 tap

- **批准记录**：2026-12-16 Round47，用户经交互确认选择「批准，按草案实现」。批准后按本文件只读方向实现；若实现中需偏离语义，先报告并重新确认。

- **日期**：2026-12-16（Round46）
- **上位依据**：已批准《设计-UI界面信息显示优化》v1.2 §4.2、§13.5、§13.6；已批准 subagent v3（行为/状态机/通知/落库/autoWake 不改）。
- **批准 gate**：§13.5 明确“真实 observer 签名在实施前随 subagent 只读补充批准冻结”；§13.6 明确“具体 tap 接口作为 v3 只读配套修订”。本文件已于 Round47 获用户批准（状态：已批准）；批准前未编码。实现进度与证据见 `PROGRESS.md`/各报告，不因草案批准而声称全部完成。
- **提案范围**：仅只读观测辅助接口；不改变调度/取消/超时/重试/落盘顺序/通知文案/autoWake/会话 schema/模型上下文。

## 一、只读进度 observer 提案

### 1.1 事件数据（仅已冻结字段语义）
复用 `CLFTypes/CLFActivity.hpp` 的 `CLFActivityPhase {Unknown,Starting,WaitingModel,ExecutingTool,Finalizing}` 与已冻结的 `CLFActivityProgress` 字段语义（不新增枚举值）：
- `m_phase`：Starting / WaitingModel / ExecutingTool / Finalizing；Unknown 不上报。
- `m_currentStep`：仅 `ExecutingTool` 时可填**工具注册名**（ASCII 短名、经后端 short-label 净化≤40）；绝不放参数、提示词、stdout、路径或模型正文。
- `m_iteration`：模型请求轮次，1-based；仅发出下一模型请求时递增，不把工具调用/重试误计为新轮（是否将重试算新轮由现 AgentLoop 既有 iteration 语义只读镜像，不新造计数）。
- `m_completedSteps/m_totalSteps`：只有在当前模型轮明确给出工具调用批次且该批长度就是真实计划时，才可填该批已完成/总数；否则均 -1。跨轮总步数未知不累加冒充 total，不估算百分比/ETA。
- `m_tokens`：本补充**保持 -1**，不新增运行中 usage 原子快照；不为了 UI 放宽“完成时才缓存 tokens”的已批准约束。
- `m_lastActivityAtMs`：由注入 `ICLFClock::steadyNowMs()` 在合法检查点取得；同一 Task 使用同一单调时钟。UI 继续 clamp/异常省略。

### 1.2 建议接口（need human approval）
新增最低层头文件（仅标准库/基础类型，不依赖 core/TUI）：

```cpp
// src/CLFTypes/CLFAgentProgress.hpp（或并入 CLFActivity.hpp）
struct CLFAgentProgressUpdate {
    CLFActivityProgress m_progress;   // 已满足 §13.5 字段合法性；未知用 -1/空/Unknown
};
class ICLFAgentProgressObserver {
public:
    virtual ~ICLFAgentProgressObserver() = default;
    // 只在子代理拥有的线程、明确检查点同步调用；实现必须非阻塞、无异常逃逸。
    virtual void onAgentProgress(const CLFAgentProgressUpdate& update) noexcept = 0;
};
```

- `CLFAgentLoop` 新增可选非拥有 setter（默认 nullptr）：`void setProgressObserver(ICLFAgentProgressObserver* observer) noexcept`。父代理/其它调用不设置时行为逐字节保持。
- `CLFSubagentManager` 为每个子 loop 安装 Manager 自有的 Task 进度 sink；不把 Manager/子对象跨线程暴露给 UI。
- 回调封装在 core 内 try/catch(...) 吞掉全部异常，不改控制流、返回值、取消标志、落盘/日志/通知。观测失败不影响子任务结果。
- 建议检查点（只在执行流天然经过处，不插入轮询/定时器/额外线程）：
  1. 子 loop 启动：Starting；lastActivity=now。
  2. 每次发模型请求前：WaitingModel，iteration=当前1-based轮，currentStep空；lastActivity=now。
  3. 收到模型响应且准备执行工具：ExecutingTool，currentStep=本次将执行工具注册名，可给该批 completed=0,total=该批调用数（仅当整批真实存在）；每次工具完成→completed+1；批完成→totalSteps=-1并进入下一检查点。若响应无工具调用→Finalizing；组装最终文本/终态前 Finalizing，currentStep空，lastActivity=now。
  4. 进入终态/取消/异常路径：不要求额外进度事件；现有 Manager 终态发布移除 active，progress 不再进入快照。迟到 observer 更新必须有 task 终态检查，不得把终态任务复活到 active 快照。
- **更新发布**：sink 自持小 mutex/atomics 更新该 Task progress（不读取子 AgentLoop 非线程安全成员）；状态/进度改变才单调 `m_revision++`。`current()` 仍按 §13.5 在 Manager 锁内复制 active-only 小向量成不可变快照，锁外原子发布，再锁外 notifier（吞异常）。高频率进度不是每步都写 transcript/会话；只重绘活动条/F2/`/tasks` 同投影。
- **无可靠数据**：未安装 observer、旧路径、尚未收到首次 update、字段非法→相应字段按 Unknown/-1/空省略；若没有合法 progress 字段则 `m_progress=nullopt`，UI 只显示 `运行中 · 耗时`。禁止从日志/耗时/工具参数猜。

## 二、类型化完成通知 tap 提案

- Manager 现成 `CLFSubagentCompletion{info,text,diagnostic,durationMs}` 保持定义与生成逻辑不变；终态在既有通知/wake 路径之后，向**独立 UI 只读通知队列**入一条不可变记录（不改变现有 `takeCompletions`/父 autoWake 的意义）。
- 建议只读 tap（need human approval）：

```cpp
struct CLFSubagentNoticeRecord {
    CLFSubagentCompletion m_completion;  // 已按既有规则生成/截断；不改文案/持久化
    uint64_t m_sequence = 0;             // 入队单调序号，仅诊断/排序，不作 noticeId
};
// Manager 新增（只 UI 泵线程调用 drain，不加子线程→UI 直接回调）
std::vector<CLFSubagentNoticeRecord> drainSubagentNotices();
```

- 入队在 Manager 自有同步下、先完成既有落盘/原通知入队之后；队列仅内存、不写会话/模型上下文、不跨 resume；大小沿用既有 completion 上限（若无则需在批准时确认；仅满时不得影响任务终态/父通知）。
- rich UI pump 线程（非子线程/非 renderer 内部）drain：每条映射 `CLFViewBlockKind::SubagentNotice`，`m_noticeId = taskId + ":" + 终态枚举码`（不拼可变文案），状态/耗时/截断正文来自 `CLFSubagentCompletion`；同 ID 同终态重复只显示一块；状态投影不解析 `emitContent` 文本。
- tap 不依赖 `autoWake`：autoWake off 用户仍看到通知；on 时父既有 wake 路径不变。rich 模式下 `emitContent` 同一通知走 legacy 抑制（以稳定 taskId/终态关联，不按文本匹配），防双打；`TurnStarted.m_notices` 等模型提示不算第二次用户通知。
- resume 只重放历史通知一次，不重新触发 tap 运行态/不重建旧 Running；具体历史持久化用什么既有字段由 v3 负责人确认，不在本草案偷偷改 schema。

## 三、建议验收（批准后另落测试方案，未执行）
- Fake AgentLoop/observer：各检查点顺序、iteration、批 steps、取消/异常 observer 吞异常不改结果、无 observer 完全原行为。
- Manager：真实子代理进 Running progress 更新 revision→终态移除；旧回调不复活；autoWake on/off 通知恰一次、noticeId稳定、不混入用户样式。
- UI：ActivityBar/F2/`/tasks` 同投影显示 phase/currentStep/轮次/合法steps/tokens省略/最近活动；无progress只 elapsed；typed notice tap drain 后 rich SubagentNotice；legacy 不双打；resume 不重建活动。
- 以上任何一项在批准并实现前都不得写成 PASS。

## 四、实施记录（Round47，仅 observer 第一阶段；tap 未实现）
- 已按草案添加 `CLFAgentProgressUpdate/ICLFAgentProgressObserver`（并入 `CLFTypes/CLFActivity.hpp`，减少头文件），AgentLoop setter + `notifyProgress` noexcept；真实 `CLFSubagentChild` 转发，fake 默认 no-op；Manager `ProgressSink` per-task mutex/optional/version/active，一次有效 update 一次新 revision快照/锁外 notifier，终态 close+unmap忽略迟到；快照仍只含 `m_tasks.listTasks()` active。
- 实际检查点：Starting（prepare成功）；每个新模型请求前 WaitingModel（iteration=1-based，内部重试不增轮）；Round61起ExecutingTool单/多工具统一由CLFToolScheduler实际handler started/finished回调驱动：工具真实运行时currentStep=工具注册名、completed/total逐工具推进（多工具顺序Exclusive 0/2→1/2→2/2；真实并行peak2 completed非递减、全部完成后currentStep空）；prepare fallback只finished计步、aborted/skipped不报；正常最终答复/触顶收尾前 Finalizing。tokens恒-1。时间用既有 `steady_clock` 毫秒（项目无现成 ICLFClock；与 Manager startedAt 同钟）。
- 自动：qa_CLFSubagentActivity 4 tests/100 asserts PASS；真实 smoke24 F2 实际目击 `执行工具 execute_command · 第1轮 · 0/1步 · 最近活动5s前`，完成通知后F2空。Starting/WaitingModel/Finalizing及1/1未在真机截图；Round55已补真实AgentLoop+MockHTTP自动序列测试（实际6事件Starting→WaitingModel1→ExecutingTool echo0/1→1/1→WaitingModel2→Finalizing2，tokens-1/lastActivity非递减；qa_CLFAgentLoop50/40230 PASS、全量84/84 11.75s），仍不替代真机每阶段截图/重试错误路径；详见对应报告。【Round48 更新】类型化通知队列/tap（§二）已按本节实现：Manager `CLFSubagentNoticeRecord` + `drainSubagentNotices/hasPending...`（与既有 completion分开，含 Cancelled，不依赖 autoWake）；Repl rich UI泵 drain→独立 SubagentNotice；noticeId=taskId:终态码。真机 Completed autoWake on/off已显示新块且无 legacy双行；Cancelled已在Round50真机color-on（/subagent kill→Warning黄⏹已取消29s+Muted已取消(kill)，无legacy重复/无自动答复，活动条消失）；Failed已在Round51真机（真实空回答→NO_COLOR [FAIL]/color-on红✗失败1s+灰Muted诊断，无legacy重复）；至此三终态均有真机显示。并发：Round52两条真实Completed同时active（ActivityBar2→1→0）typed按完成顺序longone→shorttwo独立无重复无legacy；Round53 temp max_active4/autoWake off真机3条同时active，ActivityBar子代理3、F2三行真实progress按start升序（A/B/C各execute_command第1轮0/1步+最近活动），typed按完成C→A→B独立无重复无legacy、F2空。仅off/NO_COLOR，4条/真实8行溢出/resume/重试压力未证，见 `报告-UI界面信息显示优化-并发类型化通知真机.md`、`报告-UI界面信息显示优化-三并发活动与通知真机.md`。详见 `报告-UI界面信息显示优化-类型化通知tap.md`、`报告-UI界面信息显示优化-类型化取消通知真机.md`。Round49补充：autoWake off typed即时显示后下次真实用户输入仍交付pending（模型答出唯一标记）；color-on正文继承绿已改显式Muted并复测标题绿/正文灰，详见 `报告-UI界面信息显示优化-类型化通知真机边界与颜色修复.md`。不把实现扩写为阶段 PASS。

## 五、当前状态与请求
- **状态：已批准（Round47 用户确认）；实现按验收逐步回填。** 批准本身不把未实现验收项写成 PASS；真实采集证据以实际代码、测试与真机为准。
