# 非 UI 间歇测试根因治理（2026-12-25）

- **任务**：用户把“`qa_CLFCuaClient` 等非 UI 间歇测试偶发失败、隔离/复跑通过但根因未定位”列为下一步要解决的问题。
- **代码提交**：`f9604c5`（父 `18e8bc3`），仅 `src/test/` 下 7 个文件；生产代码 **0** 改动。
- **验证对象**：Windows Debug，`v0.13.1`；全量仍为 **85 个 targets**。
- **最终实测**：`ctest -j12` 故意超订全量 **30/30 轮通过**；正常门禁 `ctest -j6` 全量 **10/10 轮通过**；每轮 85/85、exit 0。
- **边界**：本轮是测试稳定性治理，不是 UI 阶段签收/90 项 PASS；前一个自动 UI goal 已完成，不重开。两次低频、证据不足的观测在下方如实列为残余，不能宣称已证明其根因。

## 一、复现与定位方法

1. 先做基线对照：正常 `ctest -j6` 全量连续 10 次全过；`qa_CLFCuaClient` 单独顺序 20 次全过。与此前“隔离/复跑通过”一致，说明不能靠单跑一次/重试得到根因。
2. 用 **`ctest -j12` 对 85 个 targets 故意超订**，增大线程调度与跨进程桌面竞争窗口；复现率从“偶发”提升到基线 8 轮中 5 轮有失败，随后按每个断言追溯代码中的 happens-before，不再靠重试掩盖。
3. 给 `qa_CLFCuaWin32Process` 临场加过前台 HWND/进程/标题、光标前后值诊断（定位后已换为生产式容错断言）；给 `qa_CLFCuaClient` 加过计数诊断（未再触发后已移除）。最终提交无调试输出/scratch。
4. 原始压测日志在 `%TEMP%\clf_flake_*_20261225\full_*.log`；逐轮摘要与证据摘录在
   [`.dsh/plans/test/evidence/non-ui-flake-20261225/`](evidence/non-ui-flake-20261225/README.md)。

## 二、确定的根因与修复

### 2.1 测试自己抢了全局前台：`qa_CLFCuaWin32Windows` ↔ `qa_CLFCuaWin32Process`

- **观测**：`qa_CLFCuaWin32Process` 的 HT-10 基线断言 `GetForegroundWindow() == foregroundBefore` 失败；诊断给出的新前台标题是 `CLFCuaCapWindow_24`、`CLFCuaCapWindow_51`，属于并行的 `qa_CLFCuaWin32Windows` HT-02 所创建的 105 个顶层窗口。
- **根因**：HT-02 用 `WS_POPUP | WS_VISIBLE` 直接创建顶层窗口，可抢走全局前台。前台窗口是会话/桌面级共享状态；另一个进程的测试即使完全不改自己的前台，也会观察到被它进程的测试窗口改变。
- **修复**：只改测试夹具，不改被测 helper 语义，也不降低可见性要求：
  - `qa_CLFCuaWin32Windows.cpp`：HT-02 的 105 个窗口以及零客户区窗口去掉创建时 `WS_VISIBLE`，增加 `WS_EX_NOACTIVATE`，创建后用 `ShowWindow(..., SW_SHOWNOACTIVATE)` 令它们仍可见、可枚举但不激活。
  - `qa_CLFCuaClient.cpp`：`RealPumpWindow` 创建时同样改为 `WS_EX_NOACTIVATE` + 不带 `WS_VISIBLE`，仍用既有 `ShowWindow(SW_SHOWNOACTIVATE)` 显示。它原本也可能激活自己的真实 helper 测试窗口。

### 2.2 桌面敏感测试彼此并行：同一 CTest `RESOURCE_LOCK`

- `src/test/CMakeLists.txt` 末尾（`WIN32`）给 7 个真实 Win32/桌面测试设置同一资源锁：
  `qa_CLFCuaClient`、`qa_CLFCuaWin32Input`、`qa_CLFCuaWin32Capture`、`qa_CLFCuaWin32Windows`、`qa_CLFCuaHelperProcess`、`qa_CLFCuaWin32Process`、`qa_CLFComputerUseManager`。
- 它们彼此串行，其他纯单测仍可并行；CTest 生成配置已核对有 `RESOURCE_LOCK "clf_cua_desktop"`。这是针对“测试共享桌面状态”的隔离，不是隐藏失败的重试包装。
- 代价：实测全量墙钟约 14–16s（旧基线约 12–13s，机器负载本身也波动）；稳定收益优先。

### 2.3 全局光标/前台可被真实外部输入合法改变

- **观测**：修窗口后仍两次见 `qa_CLFCuaWin32Process` 光标前后不等：`(3920,71)→(3922,61)`、`(3108,647)→(3103,647)`。全仓搜索确认 CUA helper/生产仅同步发窗口消息，没有 `SetCursorPos` / `SendInput` / `SetForegroundWindow` 调用；这属于会话级外部输入。
- **修复**：测试在发起 helper 调用前后读取 `GetLastInputInfo` 的 tick；仅当 after 非 0 且与 before 不同（有外部输入时间戳推进的独立证据）时，才允许全局前台或光标与基线不同。若时间戳未推进（包括 `GetLastInputInfo` 失败导致两次读数不可区分），仍必须严格不变。剪贴板序号断言始终严格相等，未放宽；helper 到达的目标窗口字符/鼠标消息断言未改。
- 这使测试只对“可归因于 helper 的变化”作硬失败，不把外部鼠标/键盘活动误算为产品错误。

### 2.4 `CLFAsyncTaskManager` 测试把 `waitForIdle()` 误当成“worker 已返回”

**happens-before 断点**：`finishTask` 在 worker 线程里先置 `phase=Terminal` 并 `notify_all`，再在锁外调 `activityChanged/wake`，最后返回 `ctx.finish()`；此后 worker 才回到测试 lambda 执行其后的赋值。`waitForIdle` 的合同只是 `activeCount()==0`（Terminal 即不等），并不等 worker 从 `finishTask` 返回，更不等 lambda 末尾的写回。故很多“finish 后主线程读 worker 的测试标志”是测试竞态，不是产品丢通知。

| 用例 | 复现/审计 | 测试错设与修复 |
|---|---|---|
| AB-10 `activeInCallback==1` | 历史及修复迭代中复现 | 取消处理器在 `cancel()` 返回前由主线程同步执行，可重入查 `activeCount()`；worker 同时看到取消后可能立即 finish，使查询值变为 0。新增 `allowFinish` gate：worker 看到取消后等主线程检查完 handler 次数/activeCount/重复 cancel 再 finish。断言未改。 |
| AB-15 终态后 `wakeCount==1` | 复现 `wakeCount.load()==1` false | `finishTask` 解锁后才调 `wake`；`waitForIdle()` 可在回调前返回。改为 `waitUntil(wakeCount==1)`，并保留最终 `==1` 检查；仍验证“完成恰一次 wake、discard 不另 wake”。 |
| AB-07 `first.load()` / `second.load()` | 复现 `first.load()` false | worker 在 `ctx.finish(Failed)` 返回后才写 `first`；主线程可先被 Terminal 唤醒。新增 `workReturned`，worker 写完 first/second 才置真；主线程 `waitUntil(workReturned)` 后再等 idle/断言。仍严格期望 first=true、second=false。 |
| AB-06 `runningFinishReturned` | 同类审计预修 | 初值 true，worker 的无效 `finish(Running)` 返回后写 false，再由 `runTask` 兜底 Failed。主线程先 `waitUntil(!runningFinishReturned)` 再 waitForIdle；原 `expect(!runningFinishReturned)` 保留。 |
| AB-08 `finishReturned` | 同类审计预修 | 初值由 true 改 false，worker 在 `ctx.finish(...Cancelled...)` 返回后写真正结果；主线程先等它变 true，再 waitForIdle 检查 remaining 状态/终态详情。原断言保留。 |

复核了本文件所有 `waitForIdle` 后的读取：其余处要么只读 manager 锁保护的状态/完成队列，要么目标标志在 `ctx.finish()` **之前**写、或已有 `waitUntil(started2/…)` 明确等待，不依赖“Terminal ⇒ worker lambda 已返回”。最终 `qa_CLFAsyncTaskManager` 隔离 30/30 通过。

### 2.5 `qa_CLFBackgroundShell`：非原子跨线程计数 + wake 发布顺序（历史 BP-06）

- **历史现象**（Round91）：`wakeSawFinish=false`，隔离/重跑过；当时无根因修复。
- **根因**：BP-06 的 `int wakeCount` 由 worker 写、主线程轮询读，是非原子 data race；并且 wake 回调先 `++wakeCount`、后读文件写 `wakeSawFinish`。主线程看到计数为 1 时，回调尚未写 flag 是合法的调度顺序，故误报“落盘未先于 wake”。
- **修复**：全文件 7 处 `wakeCount` 改为 `std::atomic<int>`；BP-06 回调改为先读文件并写 `wakeSawFinish`，再 `++wakeCount`；主线程等待 `wakeCount.load()==1`。用原子 release/acquire 保证发布。没有改落盘顺序或 prod 实现。

### 2.6 `qa_CLFPasteCoalescer` P1：确认标志先于锁外 wake 回调

- 复现：`P1 Return 后静默 → 确认提交一次`，`wakes.load()>=1` false。
- 根因：定时线程先 `m_pendingConfirmed.store(true)`，解锁后才调用 `wakeCb`（`CLFPasteCoalescer.cpp:35–40`）；测试 `waitConfirmed` 与 `consumePendingConfirmation` 可在回调发生前完成，随后立即读 `wakes` 为 0。`confirmed` 是状态，`wake` 是稍后的异步通知，二者没有“consumer 已 consume ⇒ 回调已完成”的关系。
- 修复：测试在消费确认后最多等 100ms、每 5ms 轮询 `wakes>=1`，再执行原断言。只调整测试观察时机，没有改 coalescer 状态机/去重/提交计数。

## 三、出现但未能完全归因的低频项（保留风险）

1. **`qa_CLFCuaClient` PT-04 一次计数断言失败**：基线超订诊断中 `g_realSlowCharCount.load()==1` false；同一结果的 `ok.m_ok && m_fromHelper`、`sent_utf16_units==1` 已通过。当时诊断只加入了日志未保留实际计数，因此不知道是 0、2 还是其他，不能把猜测写成根因。该窗口原也用 `WS_VISIBLE` 激活；本轮改成 `WS_EX_NOACTIVATE` + `SHOWNOACTIVATE` 并受桌面锁隔离，消除一个可导致外部输入/窗口消息干扰的环境因素。**从隔离/窗口修复后的 85 轮全体积（中间各阶段 10+15+20+30+10）未再出现**；原始一次性失败仍保留在报告中，不声称已由精确复现证明修复。
2. **`qa_CLFTerminalEventAdapter` 一次失败**：基线 `full_2.log` CTest 报 Test #73 Failed 4.25s，但文本证据没有该程序的断言细节（不能确定断言、崩溃或资源问题），也未单独稳定复现。该 target 未被改动、不在桌面锁内；自那以后 85 轮全体积未再出现。作为未归因低频风险保留，若再生需抓该进程退出码/输出/故障转储。

## 四、最终验证与修改面

修改文件（全部测试）：

- `src/test/CMakeLists.txt`：7 个桌面敏感 target 的 `RESOURCE_LOCK clf_cua_desktop`。
- `src/test/qa_CLFCuaWin32Windows.cpp`、`src/test/qa_CLFCuaClient.cpp`：可见窗口创建不激活（`WS_EX_NOACTIVATE` + `SW_SHOWNOACTIVATE`）。
- `src/test/qa_CLFCuaWin32Process.cpp`：真实外部输入时间戳推进时容忍全局前台/光标变化；clipboard 与窗口消息严格断言不变。
- `src/test/qa_CLFAsyncTaskManager.cpp`：AB-06/07/08/10/15 的确定性等待/gate；保留原行为期望并收尾 `wakeCount==1`。
- `src/test/qa_CLFBackgroundShell.cpp`：wakeCount 原子化，BP-06 先发布文件检查结果再发 wake 计数。
- `src/test/qa_CLFPasteCoalescer.cpp`：P1 等锁外 wake 回调到有界期限后再断言。

验证结果（最终提交 `f9604c5`）：

- `cmake --build build --config Debug -j6`：exit 0。
- `ctest --test-dir build -C Debug --output-on-failure -j12`：**30/30 轮全量 85/85 PASS，exit0**，平均 14.57s，13.99–15.61s。
- `ctest --test-dir build -C Debug --output-on-failure -j6`：**10/10 轮全量 85/85 PASS，exit0**，平均 14.32s，14.11–14.68s。
- `qa_CLFAsyncTaskManager.exe` 最后补强 `wakeCount` 终值断言后隔离连跑 **30/30 PASS**。
- `.\bin\Debug\CLFCode.exe --version`：`v0.13.1`。
- 逐轮证据：[`final-j12.tsv`](evidence/non-ui-flake-20261225/final-j12.tsv)、[`final-j6.tsv`](evidence/non-ui-flake-20261225/final-j6.tsv)、[`history.tsv`](evidence/non-ui-flake-20261225/history.tsv)；说明与失败原文摘录见证据目录 README。

## 五、结论与残余

- 已确定并修复本轮能复现的主因：测试窗口抢全局前台；并行测试共享桌面状态无隔离；测试把 `waitForIdle` 当 worker 已返回；跨线程普通 int/发布顺序错误；确认标志先于锁外回调却立即读回调计数。
- 修复均落在测试/CTest；没有删除失败断言、没有加自动重试掩盖、没有改生产逻辑来适配测试，也没有把原来的失败首跑抹去。
- **残余（不得写成零风险/已证明永不复发）**：CuaClient 的一次实际计数未知，TerminalEventAdapter 一次失败无断言细节；隔离后 85 轮未复现只说明有限样本下显著收敛。真实外部输入容错只在 `GetLastInputInfo` 推进时容忍前台/光标，clipboard 仍硬断言。后续若复发，应优先携带实际计数、目标 HWND/线程及该 target 自身退出码和完整输出。
- 本次没有 UI 代码/界面/正式 golden/人工 UI-M 的新变化；原自动 UI goal completed 状态不变，长期 UI 签收 backlog 仍由 UI 线另行处理。
