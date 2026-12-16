# UI 界面信息显示优化 — V2a 真实 Subagent ActivitySource（Manager → 原子快照 → Hub）验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `60827e7`（web_fetch 冒烟证据）
- **依据**：设计 v1.2 §13.5（active-only 不可变快照、Manager 锁内构建/锁外原子发布、新 Manager 新 epoch、终态移除）；测试 UI-ACT-01/02/06/07 的真实 subagent 源集成部分
- **状态**：**`CLFSubagentManager` 已实现 `ICLFActivitySource` 并在 launch 成功/终态后发布 active-only 原子快照；真实 fake-child 集成测试 + Hub/ActivityText/ActivityPanel 联调通过。** **尚未把该 source 注册到 main/Repl 的 Hub，也无 ActivityBar/F2//tasks/Progress observer/类型化通知 tap；非阶段验收。**

## 一、实现

### 1. `CLFAsyncTaskManager` 新增只读活动变化钩子（通用、默认空=旧行为）
- 公有 `setActivityChangedCallback(std::function<void()>)`；成员 `m_activityChangedCallback`（均在既有 m_mutex 下读写/拷贝）。
- `launch` 成功启动线程后、在管理锁外调用回调（invokeIsolated 吞异常）；线程创建失败路径也回调（反映无 active）。
- `finishTask` 在终态落定（含 Cancelled）、解锁后先回调 activityChanged 再 wake；不改变完成队列/wake/终态语义。
- 回调仅通知“可拉取小快照”；不传状态、不修改任务表、不在管理锁内执行、不替代 wake/通知。

### 2. `CLFSubagentManager : public CLFTypes::ICLFActivitySource`
- `current() const` → `std::atomic_load(&m_activityPublished)` 读取 `shared_ptr<const CLFActivitySnapshot>`（C++17 free atomic shared_ptr；UI 不持 Manager 锁）。
- 构造：进程内静态 `atomic<uint64_t> nextEpoch{1}` 取唯一单调 epoch；注册 `m_tasks.setActivityChangedCallback([this]{ publishActivitySnapshot(); })`，初始发布空快照 revision=1。
- `publishActivitySnapshot()`：`m_activityPublishMutex` 串行发布，`m_revision=++m_activityRevision`，`m_epoch=m_activityEpoch`；在锁外（相对 AsyncTaskManager 锁）调用既有 `m_tasks.listTasks()` 读 active，构建不可变小快照后 `std::atomic_store`。不新增线程、不写会话/模型、不改任务状态机/结果截断/通知。
- 映射：`id=taskId`、`kind=Subagent`、`name=info.m_label`、`status=Running`（v3 未产生 Q/F 状态，不造）、`startedAtMs=steady_clock time_since_epoch ms`、`progress=nullopt`（无 observer 前不造阶段/步骤/tokens）。终态任务已由 AsyncTaskManager 置 Terminal 并从 listTasks 排除 → 下一次发布从 active 移除。
- 析构：先清 activity/wake 回调，再既有 cancelAllAndJoin("exit")。**生命周期约定**：使用方须在 Manager 销毁前从 Hub unregister（当前 main/Repl 尚未接线，尚无此风险；未来接线必须遵守）。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0（一次 clf_core C++17 atomic<shared_ptr> 不可用→改 free atomic_load/store；一次 test cfg 名与 Boost.UT::cfg 冲突→改名 baseCfg，均修复后成功） |
| 新真实源集成测试 | `.\bin\Debug\qa_CLFSubagentActivity.exe` | **PASS — 2 tests / 53 asserts**，exit 0 |
| 相关回归 | `qa_CLFSubagentManager` 14 tests/169 asserts；`qa_CLFAsyncTaskManager` 19/339；`qa_CLFBackgroundShell` 26/355 | PASS，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **83/83 passed，21.02s**，exit 0（原82+新1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFSubagentActivity` 覆盖（fake blocking child，不走网络）：
1. Manager 初始 `current()` 非空、epoch>0、rev=1、items 空；Hub 注册非拥有别名并 pump 接受初始空 rev1 → activeCount0。launch("reviewer") 成功等待 started：当前快照 epoch 同、revision 增、唯一 active 项 id=taskId/kind Subagent/name reviewer/status Running/startedAtMs>0/progress 无；Hub pump 后按 kind 计数 1、currentItems id 一致；`formatActivitySummary`=`子代理 1`；`buildActivityPanel` total1/hidden0/行起始 `reviewer · 运行中`。释放 child→Manager 发布空快照（epoch同、rev再增）、activeCount0；Hub pump 后计数0/items空；`takeCompletions` 仍返回原1条 Completed 结果、id一致（原完成/通知路径未破坏）。
2. launch→cancel("test-kill")→释放阻塞→终态 Cancelled 落定后 `current()` items空、activeCount0。新 Manager epoch 严格大于旧、初始空 rev1。新 Manager 注册 Hub launch→pump active1 id正确；释放完成→pump计数0。

## 三、未做 / 偏差（不宣称）

- **尚未消费到 UI**：main/Repl 未把 `subagentManager` 注册进 `CLFActivityHub`，无 ActivityBar 展示、F2、`/tasks`、活动计数；现在只是 provider+纯层/测试可消费。
- **无进度 observer**：m_progress 永远 nullopt，无 phase/currentStep/iteration/steps/tokens/lastActivity；不显示耗时（UI 未接），不证明 PRG-01/02 实采；ACT-06 状态只有 Running，Queued/Finishing 映射未接。
- `listTasks()` 在 AsyncTaskManager 中未区分内部 Finishing，因此快照将预留终态的任务也映射 Running（与原对外语义一致）；未证明 finisher 阶段/终态竞态压力（ACT-10）、Manager 析构期间 source 并发访问、epoch reset 真实调用；无类型化通知 tap/SubagentNotice（ACT-09/11）。
- 仅 fake child 集成，无真实模型子代理调用/无 UI 冒烟；无截断 total>50 active 策略（m_maxActive 小正常）；ActivityHub unregister-before-destroy 约定尚未由接线代码强制。
- 其他缺口仍在：BackgroundShell source、ActivityBar/F2//tasks、完整 DiffCard、plain、详情分区/复制/锚定、search/list facts、typed warnings/safeInput。无正式 UI-ACT 整条/阶段 PASS；90 项未整体回填。

## 四、下一步

把 `subagentManager->current()` 源在 main/Repl 生命周期安全注册 Hub，并在 TUI 接 ActivityBar/F2//tasks（用已有 ActivityText/Panel 纯函数）；或 BackgroundShell source / 其他 V1 缺口。
