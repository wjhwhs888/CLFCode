# UI 界面信息显示优化 — V2a `/tasks` 只读命令接线与真实子代理冒烟（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `133dd2e`（ActivityBar/F2 接线）
- **依据**：设计 v1.2 §13.5、测试 UI-ACT-08 `/tasks` 与 F2 同投影、空态精确、只读无变更/取消
- **状态**：**`/tasks` 已注册为内置只读命令，经 Dispatcher 注入 Hub currentItems provider，复用 `buildActivityPanel` 冻结投影；自动 dispatcher 测试 + 真实 subagent CUA 空/活跃/终态空验证通过。** 已知命令输出仍在 legacy 基础缓冲导致 rich 显示顺序混排（未修）；非阶段验收。

## 一、实现

- `CLFCommandDispatcher.hpp`：include `CLFTypes/CLFActivity.hpp`；新增 `CLFActivityItemsProvider = function<vector<CLFActivityItem>()>`、`setActivityProvider`、`activityItems()`（构造时/未注入返回空）；成员 `m_activityProvider`。
- `CLFCommands.cpp`：
  - include `CLFView/CLFActivityPanel.hpp`/`CLFActivityText.hpp`（clf_tui 已有 clf_view 依赖）。
  - 新 `cmdTasks(args,output,provider)`：有参 → `用法：/tasks\n`（不查源）；空 items → `没有正在运行的任务\n`；非空 → `buildActivityPanel(items, steadyNowSecondsMs, 默认8行)` 逐行 `line+"\n"`。不取消/不改 items/不写会话/不自行造终态。
  - `registerBuiltinCommands` 在 `/subagent` 后注册 `/tasks`，描述 `查看正在运行的任务（只读，与 F2 同投影）`；`/help` 与命令候选动态来自同一注册表。
- `CLFRepl` 构造：设置 `m_dispatcher->setActivityProvider([this]{ return m_activityHub.currentItems(); })`（构造已注册 subagent source 并 pump 初始空快照）；读取的是 Hub 当前聚合拷贝，与 F2/ActivityBar 同一数据源。`/tasks` 与 legacy `/subagent list` 独立，不替换既有命令。
- 更新 `qa_CLFCommandDispatcher` 注册序全集加入 `/tasks`（原命令顺序保持）；既有 /help、前缀匹配等测试同步。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| Dispatcher 测试（扩写） | `.\bin\Debug\qa_CLFCommandDispatcher.exe` | **PASS — 16 tests / 178 asserts**，exit 0（原15 tests；新增 M-TASKS，全集加 `/tasks`） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **83/83 passed，15.88s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增 `M-TASKS` 断言：
- 未注入/provider 返回空：`/tasks` → 恰 `"没有正在运行的任务\n"`，provider 调用1次。
- 9 个 Running、startedAt 倒序注入：输出以 `job-0 · 运行中` 开头、含 `job-7 · 运行中`、不含 job-8（只计溢出）、含 `… 另有 1 项（/tasks）`、含换行；快照 size/id/status 顺序与调用前完全一致；重复调用输出相同（只读）；provider 调用次数每次+1。
- 带参 `/tasks now` → 恰 `"用法：/tasks\n"` 且不调用 provider（不产生取消/变更）。

## 三、真实 TTY CUA 冒烟（开发者，非正式 UI-M）

证据：`testCLFCode/ui_test/results/rich-tasks-smoke-20261216/`（3 png + README），Windows Terminal 新窗口 `CLFCode UI smoke9 tasks`，NO_COLOR → rich color off，local deepseek-flash：
1. `/tasks` 空态实际输出 `没有正在运行的任务`。
2. CUA 请求模型真实派发 `subagent`：description `taskscheck`，prompt 要子代理执行 `execute_command Start-Sleep -Seconds 10` 后回复 done；父回合 `dispatched` 后 ActivityBar 出现 `⚡ 子代理 1  F2 查看`。
3. 活跃期间 `/tasks` 实际输出 `taskscheck · 运行中 · 7s`（与 ActivityBar 同时可见）；未取消任务。
4. 约12秒后子代理完成（8012 tok）：既有完成通知/autoWake 父最终答复正常，ActivityBar 自动消失。
5. 完成后再次 `/tasks` → 输出 `没有正在运行的任务`；`/exit` 正常退出。

**观察到局限（未修）**：`/tasks` 仍经 `output->emitContent` 写 legacy 基础内容缓冲；rich `contentSnapshot` 基础缓冲排在全部 view 行之前，因此截图中空态/活跃/完成后命令输出出现在 transcript 上方，而非紧接命令输入的时间位置（`tasks-active.png` 可见旧空态行在活跃行上方、两行均在 rich 对话之上）。功能正确但观感顺序待后续把命令响应纳入视图层。不把该 UX 混排列 PASS。

## 四、未做 / 偏差（不宣称）

- 真实只 1 个子代理；真实 `/tasks` 多 active 排序/8行溢出/`… 另有 N 项` 未实显（自动命令测试用9项合成验证同投影）；`/tasks` 非自动刷新，需再次输入。
- 无 BackgroundShell source（分桶仅有 Subagent 真数据）；无 progress observer；ActivityBar/F2 的其它边界（activity_bar=false/plain/多任务/组合键）见前批未做；完成通知 tap 未做。
- `/tasks` 通过 provider 读取 Hub 聚合；只在 Repl 正常 UI 主线程泵后最新。无独立生命周期/并发压力测试本批。
- 完整 DiffCard、plain、详情分区/复制/锚定、search/list facts、typed warnings/safeInput 仍缺。无正式 UI-ACT-08/PRG 整条或阶段 PASS；90 项未整体回填；无人工 UI-M 签认。

## 五、下一步

rich 命令输出纳入视图/修正顺序；BackgroundShell ActivitySource；progress observer/多任务边界；或完整 DiffCard/plain/详情。
