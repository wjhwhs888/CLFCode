# UI 界面信息显示优化 — V2 多工具逐步进度：scheduler真实started/finished→AgentLoop observer

- **日期**：2026-12-16（Round61，用户续做V1/V2后）
- **基线**：v0.13.1；`72bd7c6`（Round60文档/代码同1627095）
- **依据**：§13.5已批准只读observer；批准补充草案“ExecutingTool currentStep仅运行中工具名/每工具完成步数，未知不造”。承接Round55单工具手工检查点，关闭Round54/60明确缺口“多工具批次只有通用执行工具、无逐步name/step”。
- **结论**：**新增CLFToolScheduler可选只读ToolProgressCallback（实际handler run开始/结束），AgentLoop由回调维护批内运行工具名/完成计数并统一发ExecutingTool进度。单工具仍原6事件；一次响应多工具（顺序Exclusive或真正Parallel峰值2）observed逐工具真实counts与currentStep，并行通知串行非递减。真实subagent F2复验仍显示progress并额外实见`等待模型·第2轮·最近活动0s前`。**

## 一、生产改动（仅只读观测，不改调度/确认/结果顺序）
### 1.1 CLFToolScheduler
- `CLFToolScheduler.hpp`：`using ToolProgressCallback=std::function<void(const std::string& name,bool finished)>`；`setToolProgressCallback`可选；成员默认空。
- `CLFToolScheduler.cpp runGroup`：局部reportProgress（空即return，try/catch全吞）。
  - 实际handler run（`m_maxParallel==1`同步路径或worker路径）：run前`finished=false`（started），run返回后`finished=true`。回调在worker线程同步调用，不阻塞调度决策/不读取结果内容。
  - prepare fallback（校验/守卫/拒绝等未运行handler）：只报`finished=true`计已处理步，不假装started。
  - aborted/skipped合成结果没有实际run事件：不报，completed自然小于total，不造完成。
- 原有调度/工具run/finalize/schedule返回结构均未改。

### 1.2 CLFAgentLoop
- `executeToolCalls(..., int progressIteration)`新增参数（仅内部调用）；开始时锁`m_progressBatchMutex`设total=toolCalls.size、completed0、running空、iteration=当前1-based轮；安装scheduler回调`notifyToolProgress(name,finished)`；schedule返回join后清空簿记（防迟到/跨批混用）。
- `notifyToolProgress`（noexcept，try/catch）：在batch mutex内：
  - started→running列表push工具**注册名**（真实call.m_name）；
  - finished→completed++（clamp≤total），从running移除一个同名项；
  - currentStep=running非空则最后一个实际仍运行的工具名，否则空（不把已完成/未启动的名字冒充当前步骤）；
  - 锁内调用既有`notifyProgress(ExecutingTool, step, iteration, completed,total)`，保证来自并发worker的回调通知次序与计数严格一致不倒退；observer契约非阻塞，不参与调度/结果。
- runTurnEx移除Round47单工具手工前后两次ExecutingTool通知；单/多工具统一走实际scheduler事件。observer仍可选/原子，无observer时计数簿记极轻且不上报；Starting/WaitingModel/Finalizing逻辑未变。tokens仍恒-1；工具名白名单净化沿用notifyProgress；不改输出/通知/会话/取消/确认/结果。
- 新增头文件成员仅`m_progressBatchMutex/m_progressBatchIteration/m_progressBatchTotal/m_progressBatchCompleted/m_progressRunningTools`。

## 二、自动验证
环境VS18多配置Debug v0.13.1。
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| 回归扩写 `qa_CLFAgentLoop.exe` | **52 tests / 40299 asserts PASS**（Round55 50/40230；本轮+2 tests/+69 asserts） |
| 连续重复qa_CLFAgentLoop | **5/5轮 PASS** 均52/40299（并行回调稳定性） |
| 相关回归 | qa_CLFToolScheduler exit0、qa_CLFSubagentActivity5/123、qa_CLFSubagentManager14/169 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，14.05s** exit0；注释收尾重建后最终再跑 **84/84 passed，26.79s** exit0 |
| `--version` | v0.13.1 exit0 |

新增/保留断言：
1. **单工具echo两轮（既有Round55）仍6事件**：Starting→WaitingModel1→ExecutingTool(echo,0/1)→(空step,1/1)→WaitingModel2→Finalizing2；tokens-1/lastActivity非递减，清空observer不上报。证明重构未破坏单工具契约。
2. **一次模型响应2个echo工具调用（Exclusive逐个run）→8事件**：Starting→WaitingModel1→ExecutingTool echo0/2→ExecutingTool step空1/2→ExecutingTool echo1/2→ExecutingTool step空2/2→WaitingModel2→Finalizing2；每个最多真实计数，已完成/尚未start之间currentStep空。
3. **两个并发安全par_echo真实并行峰值2**：handler内active/peak原子实测peak==2且每个sleep60ms；一次响应两调用→8事件。ExecutingTool事件completed序列非递减、final==2、total2；运行中尚<2时见currentStep=par_echo，completed==2时currentStep空；回调经batch mutex串行通知。重复5次PASS。

## 三、真实rich CUA smoke33（开发者非正式）
- 默认本地配置rich/NO_COLOR/autoWake on/local deepseek-flash，v0.13.1新二进制，无临时配置。父真实调用subagent `hookcheck` → 子代真实execute_command PowerShell Sleep12→HOOK_PROGRESS_OK；父先waiting、ActivityBar子代理1。
- `waiting-model-round2-hook.png`：F2实际 `hookcheck · 运行中 · 12s · 等待模型 · 第 2 轮 · 最近活动 0s 前`。生产路径已由scheduler started/finished回调驱动，单工具结束后真实进入第2轮等待模型；这也是首次真机截到**WaitingModel**阶段（前批只目击ExecutingTool/终态）。
- `completion-and-f2-empty.png`：typed完成 `[OK] 子任务结果 · hookcheck · 完成 · 14s · 8176 tok`+正文含HOOK_PROGRESS_OK；F2 `没有正在运行的任务`、ActivityBar消失、父autoWake解释；/exit正常回退出、窗口关闭；进程0。证据 `testCLFCode/ui_test/results/rich-hook-progress-smoke-20261216/`（README+2png）。
- 本轮真机F2打开时单工具ExecutingTool阶段已过（未截ExecutingTool新hook版本；Round47真实截图是旧单工具手工代码路径）；1/1瞬时态未真机截图，但自动序列精确断言。未真实逼迫模型一次响应多个工具，逐工具多调用由自动测试证。

## 四、边界/剩余
- progress真实多工具只有自动MockHTTP；未真机一次subagent响应多个工具/F2 currentStep逐步变化。Completed/Cancelled/Failed/typed边界沿用Round48–53，本轮未改typed。
- fallback只finished、aborted/skipped不报的设计未新增专门自动用例（本轮测试是正常parallel/exclusive）；错误/重试/取消/触顶下observer序列仍不完整；BackgroundShell仍无progress；tokens恒-1；无真实8行溢出/50cap压力。
- 仍无正式UI-M/golden/正式90项整体回填/阶段PASS；V1完整DiffCard/锚定等剩余同Round60交接；整体目标未完成保持active。
