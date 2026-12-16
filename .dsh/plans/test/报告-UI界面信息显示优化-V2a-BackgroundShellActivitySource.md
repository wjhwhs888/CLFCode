# UI 界面信息显示优化 — V2a BackgroundShell ActivitySource 与真实后台任务 UI 冒烟（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `0a435f6`（rich 命令响应顺序修复）
- **依据**：设计 v1.2 §13.5 active-only/原子快照/epoch/revision/子类分桶；测试 UI-ACT-06/07/08 的后台源部分
- **状态**：**`CLFBackgroundShellManager` 已实现 `ICLFActivitySource` 原子快照并接入 CLFRepl Hub；ActivityBar/F2 现可由真实后台 shell 任务驱动。自动 fake-runner 集成 + 真实 deepseek-flash `run_command_background` 两次 CUA 冒烟。** 无 progress observer/真实多 active/取消 UI 验证；非阶段验收。

## 一、实现

- `CLFBackgroundShellManager : public CLFTypes::ICLFActivitySource`
  - 构造：静态原子 `nextEpoch{1}` 分配进程内唯一 epoch；`m_tasks.setActivityChangedCallback([this]{publishActivitySnapshot();})`；初始发空快照 revision1。
  - `publishActivitySnapshot`：`m_activityPublishMutex` 串行、`m_revision=++m_activityRevision`；锁外（相对 AsyncTaskManager 锁）`m_tasks.listTasks()` 构建 active-only 不可变小快照后 `std::atomic_store`；随后拷贝外部 notifier 在锁外调用并吞异常。
  - 映射：`id=taskId`、`kind=BackgroundJob`、`name=info.m_label`（makeBackgroundJobLabel）、`status=Running`、`startedAtMs=steady epoch ms`、`progress=nullopt`。`m_maxActive` 小，未做>50附加。
  - `current() const` 用 `std::atomic_load(&m_activityPublished)` 无锁读取；析构先清外部 notifier 与 AsyncTask activity callback 再 cancelAllAndJoin。
- `CLFRepl`：构造同时以非拥有别名注册 `m_backgroundShell` 到 `m_activityHub`（m_bgActivitySourceId）并 pump 初始空；run 设置 backgroundShell 外部 notifier→`hub.notifyChanged(m_bgId)`；loop 后清空 notifier/wake；析构先清 notifier再 unregister 两个 source。ActivityBar/F2/`/tasks` 无需改动即消费 Hub 聚合（后台任务分桶真实化）。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 新后台 Activity 集成测试 | `.\bin\Debug\qa_CLFBackgroundActivity.exe` | **PASS — 2 tests / 55 asserts**，exit 0 |
| 相关回归 | `qa_CLFBackgroundShell` 26 tests/355 asserts；`qa_CLFSubagentActivity` 3/67 | PASS，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，24.63s**，exit 0（原83+新1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFBackgroundActivity`（fake blocking runner，不启真实进程）：
1. 初始 current 非空 epoch>0/rev1/items空；Hub 注册别名+notifier 后 pump dirty clear。`launch("echo tasks","")` 成功→notifier≥1、Hub dirty、current revision增/epoch同、唯一项 id/kind BackgroundJob/name=makeBackgroundJobLabel("echo tasks")/Running/startedAtMs>0/progress无；Hub pump后 activeCount(kind BackgroundJob)=1/Subagent=0、摘要 `后台任务 1`、Panel行以 `<label> · 运行中` 开头。release→runner exit0→终态快照空→Hub pump计数0/items空；`takeCompletions` 仍1条同id/result非空；runner无取消轮询。
2. 第二 Manager：launch→设置 throwing notifier→`cancel(id,"test-kill")`→释放阻塞→终态 Cancelled 移除 active、activeCount0（异常被吞无崩溃）。新 Manager epoch更大/空/rev1；Hub pump后 activeCount1、kind BackgroundJob；完成 release→空、Hub pump0。

## 三、真实 TTY CUA 冒烟（开发者，非正式 UI-M）

证据 `testCLFCode/ui_test/results/rich-background-activity-smoke-20261216/`（README + 3 png），Terminal 新窗口 `CLFCode UI smoke11 bgactivity`，NO_COLOR→rich color off，local deepseek-flash：
1. 模型真实调用 `run_command_background` 运行 `powershell -NoProfile -Command "Start-Sleep -Seconds 15"`，父回复 started；底部真实出现青色 **`⚡ 后台任务 1  F2 查看`**。
2. 约15.2s 完成：既有通知 `后台命令 job-1933fa76 已完成：退出码 0，耗时 15.2 秒，没有输出。`，autoWake 父模型回复；**bar自动消失**；F2 面板（刚好在完成边界打开）显示 `没有正在运行的任务`。
3. 再让模型真实调用同一工具运行 `Start-Sleep -Seconds 25` → 活跃期间：
   - `activitybar-background-active.png`：底部 `⚡ 后台任务 1  F2 查看`（同时有第一次完成通知）。
   - `f2-background-active.png`：按 F2 → 面板一行真实后台项 `powershell -NoProfile -Command "Start-Sl · 运行中 · 13s`（sanitized/≤40 ASCII label、耗时可读），ActivityBar仍显示。
4. 约25.2s 第二任务完成：通知 `后台命令 job-9905a9eb 已完成：退出码 0，耗时 25.2 秒，没有输出。`；bar消失；仍开的F2自动变 `没有正在运行的任务`（`completed-f2-empty.png`）；再按F2关闭、`/exit`正常、窗口关闭。

## 四、未做 / 偏差（不宣称）

- 真实只后台任务单源、两个先后任务；**未真机验证 Subagent+Background 同时 active 的混合分桶计数**（纯摘要函数与各自源/Hub单测过）；真实 active F2只有1行，未真机多 active/8行溢出/排序/取消 UI 清除。
- 无 progress observer：仅 Running+elapsed，无 phase/步骤/tokens/最近活动；Queued/Finishing 未映射（Async底座只对外 Running），不显示百分比/ETA。
- `m_name` 来自既有 label（可能含命令文本）由 UI `normalizeActivityShortLabel` 截为40 ASCII；截图可见命令标签被截断。完成通知仍既有 legacy 路径（无类型化 notice tap）。未测 activity_bar=false/plain/confirm/F12 与 F2 同按。
- 其他缺口：完整 DiffCard、plain、详情分区/复制/锚定、search/list facts、typed warnings/safeInput、通知 tap。无正式 UI-ACT/PRG整条或阶段 PASS；90项未整体回填；无人工 UI-M签认。

## 五、下一步

Progress observer（phase/steps/tokens/lastActivity 真实采集）与 UI-PRG 边界；activity_bar=false/plain/多任务/取消 UI；或完整 DiffCard/其他 facts。
