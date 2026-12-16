# UI 界面信息显示优化 — V2 真实 subagent progress observer 第一阶段（已批准只读补充）

- **日期**：2026-12-16（Round47）
- **基线**：v0.13.1；`8eaff91` + 本轮代码
- **批准记录**：Round47 用户经交互确认选择「批准，按草案实现」；`设计-subagent只读进度与通知tap补充.md` 状态由 draft 更新为已批准。批准仅解锁实现，不等于验收完成。
- **结论**：**真实子代理 AgentLoop 的只读检查点已通过每 Task ProgressSink→CLFSubagentManager 原子 active-only 快照→Hub→F2/`/tasks` 同投影显示；真机 F2 实见 `执行工具 execute_command · 第1轮 · 0/1步 · 最近活动`，完成通知后 F2 自动空。** 仅第一阶段：typed通知tap未做，多工具逐步等有边界。

## 一、实现
- `CLFTypes/CLFActivity.hpp` 追加 `CLFAgentProgressUpdate{CLFActivityProgress m_progress}` 与 `ICLFAgentProgressObserver::onAgentProgress(...) noexcept`，不改既有冻结类型/enum值。
- `CLFCore/CLFAgentLoop.hpp/.cpp`：
  - 可选原子 observer 指针 setter，默认 null：无 observer 时 `notifyProgress` 立即返回，不触碰输出/通知/IO/任务状态。
  - `notifyProgress` noexcept + try/catch(...) 全吞；只产生固定 phase、ASCII 白名单 `[A-Za-z0-9_.-]`≤40 currentStep（仅 ExecutingTool 保留）、合法 iteration≥1、合法 steps completed/total、tokens 固定 -1、lastActivity 用 `steady_clock` epoch ms（项目无现成 ICLFClock；与 Manager startedAt 同钟）。
  - 检查点：prepare 成功→Starting；每轮发模型请求前→WaitingModel（iteration=循环+1，内部重试不增轮）；收到工具调用且未 concluded→ExecutingTool；正常最终答复或触顶收尾前→Finalizing。
  - **单工具批次**：开始 ExecutingTool currentStep=注册工具名、completed0/total1、当前轮；`executeToolCalls` 正常返回后 ExecutingTool currentStep空、completed1/total1。**多工具批次**：仅 ExecutingTool 通用（currentStep空、steps=-1），不把首个工具名冒充当前步骤；无逐工具开始/完成钩子。
  - 中断/错误/触底等既有控制流不变；tokens运行中不读 child/不新增 usage 原子。
- `ICLFSubagentChild` 默认 no-op `setProgressObserver`（fake/旧 child 无需改）；真 `CLFSubagentChild` override 转发 `m_loop->setProgressObserver`，调用包 try/catch。
- `CLFSubagentManager`：每 Task 创建 `shared_ptr<ProgressSink>`（自有 mutex、optional progress、version、active、owner/taskId）。登记活动映射后安装给真实 child。Sink 再次校验 phase/currentStep白名单、iteration、steps范围、tokens强 -1、lastActivity；有意义 progress 写入，无则 nullopt；仅更新成功后调用 owner `onSubagentProgress(taskId)`。
- `onSubagentProgress` 只触发既有 `publishActivitySnapshot()`：同 `m_activityPublishMutex`、revision++、仍由 `m_tasks.listTasks()` active-only 驱动、不可变 shared snapshot 原子发布、锁外 notifier 吞异常。`publishActivitySnapshot` 对每个 active id 读映射→sink->copy；无 observer/尚未有更新为 nullopt，不估算。
- 终态 `onTerminal` 第一件事 `ProgressSink::close()`（active=false, progress reset, owner=null）+ 移除映射；迟到 observer 直接 return，后续快照仍无该任务，不复活 active。Manager析构 cancelAllAndJoin 后清映射/close。既有 completion、recent、父通知、wake、持久化、SessionWriter/CLFEventBus 均不改。
- UI 层未改：既有 `formatActivityLine`/`buildActivityPanel`/F2/`/tasks` 消费 progress，自动之前仅 fake/纯函数；本轮首次由真实 source 填入。

## 二、自动验证
环境 Windows VS18 多配置 Debug v0.13.1。

| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| SubagentActivity（扩写）`qa_CLFSubagentActivity.exe` | **4 tests / 100 asserts PASS**（原3/67；新增1测试33断言） |
| 相关回归 | `qa_CLFSubagentManager` 14/169、`qa_CLFActivityText` 8/76、`qa_CLFActivityPanel` 4/43、`qa_CLFAsyncTaskManager` 19/339、`qa_CLFAgentLoop` 49/40196 PASS；`qa_CLFToolScheduler` exit0 |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，22.56s**，exit0 |
| `--version` | v0.13.1 exit0 |

新增 `qa_CLFSubagentActivity` `已批准只读进度 observer`：
- `ProgressChild` fake 实现 `setProgressObserver` 保存 Manager 安装的 observer，在 run 自有线程同步回调 Starting（非法 currentStep/iteration0/tokens999 被规范清空/-1/-1）和 ExecutingTool（currentStep 为 `"read_file; ESC[参数秘密"` →白名单净化 `read_file`；iteration2，completed1/total3，tokens999→强制-1，lastActivity=steady now）。
- 断言 Manager.current active item：id真taskId、kind/name/status/start；progress有值且 phase ExecutingTool、currentStep read_file、iteration2、1-of-3、tokens -1、lastActivity正且在start附近；notifier计数≥2（Starting+Executing）且 Hub dirty；Hub.pump 后同 progress 到 currentItems；`formatActivityLine(now=start+1500)` 为 `运行中 · 1s · 执行工具 read_file · 第 2 轮 · 1/3 步`，独立 now=last+1500 得 `最近活动 1s 前`；无 `tok`/ESC/秘密。Panel行含同一显示。
- release 后终态快照空→Hub active0/currentItems空；既有 takeCompletions 仍1条。
- 既有默认 no-observer 测试仍断言 progress=nullopt，确认不造。

说明：该测试证明真实 Manager sink/快照/Hub/文本消费，但 fake child 不经过 CLFAgentLoop::notifyProgress；本轮未新增独立的 AgentLoop逐阶段序列单测。AgentLoop 真实采集证据来自下面的真机。

## 三、真实 rich TUI CUA（smoke24，开发者非正式）
- 默认本地配置（rich/NO_COLOR/color off/verbose off），local deepseek-flash；无临时配置。CUA 真实请求父代理调用 `subagent`，子代理真实调用 `execute_command` 运行 PowerShell Sleep18/10。
- **F2实时 progress** `progress-executing-tool.png`：真实 `progcheck` 活跃时：
  `progcheck · 运行中 · 6s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 5s 前`
  （ActivityBar `⚡ 子代理 1 F2查看`，F2标题 `● 活动任务（F2 关闭）`）。这是真实 AgentLoop 检查点→Manager sink→Snapshot→Hub→F2真实投影。
- **完成清空** `progress-complete-f2-empty.png`：屏幕 `↳ 子任务 progcheck 完成 (20s · 8175 tok)`，F2 `没有正在运行的任务`，活动条消失，父答复 `done`；既有通知/autoWake未变。
- 第二轮真机 `phasecheck` Sleep10：F2活跃时实际 `phasecheck · 运行中 · 2s · 执行工具 execute_command · 第 1 轮 · 0/1 步 · 最近活动 1s 前`（未另存重复截图）；最终 `↳ 子任务 phasecheck 完成 (12s · 8215 tok)`、F2空、`/exit` 正常保存退出回 PowerShell、窗口关闭。完成通知的8175/8215tok仍是既有终态缓存，不是运行中 tokens。
- 证据 `testCLFCode/ui_test/results/rich-progress-observer-smoke-20261216/`（2png+README）。

## 四、边界/未完成（不得写成整条V2 PASS）
- **typed completion notice tap/noticeId未实现**：完成通知仍 legacy emitContent；§13.6队列/drain/rich抑制/autoWake off通知等留待后续。当前批准草案的 observer 第一部分已落地，tap为未做。
- 真机仅目击 `ExecutingTool`（iteration1、0/1、execute_command、最近活动）及完成→active清空；Starting/WaitingModel/Finalizing、completed1/1、错误/取消路径未在真机截图；无 AgentLoop observer 逐阶段单测。多工具批次只通用 phase无step/计数，逐工具开始/完成无钩子；BackgroundShell 仍无 progress。
- tokens运行中恒未知省略；未产生 Queued/Finishing；无百分比/ETA；无压力/50 cap/迟到并发专门压测（close+map guard代码已设，fake终态后未直接迟到调用指针防UAF测试）。私有 `ProgressSink` 为 cpp 实现，内部 version 仅用于变更，不替代 snapshot revision（每次有效事件发布新 revision）。
- 无正式 UI-M、golden、90项回填；无阶段/整体目标 complete。

## 五、下一步
类型化通知 tap 仍为主线；可补 AgentLoop observer 序列自动测试/多工具逐工具进度/BackgroundShell progress，或继续 V1 DiffCard/复制锚定。
