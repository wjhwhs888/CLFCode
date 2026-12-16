# UI 界面信息显示优化 — V2a ActivityBar / F2 面板接线与真实子代理冒烟（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `cc42b51`（真实 Subagent ActivitySource）
- **依据**：设计 v1.2 §13.5、测试 UI-ACT-06/07/08 的 rich 基础展示（active-only 计数、F2 展开、空态、终态移除）
- **状态**：**真实 Subagent ActivitySource 已构造注册到 CLFRepl 的 Hub；rich 视图显示 ActivityBar，F2 展开/关闭只读面板，真实 CUA 子代理活跃→完成全流程已验证。** 仍未做 `/tasks`、BackgroundShell source、progress observer、排序/8行溢出的真实多任务、activity_bar=false/plain 等；非 V2/V3 阶段验收。

## 一、实现

### 1. 发布后锁外通知
- `CLFSubagentManager::setActivityChangedNotifier(cb)`：可选外部只读通知；`publishActivitySnapshot` 在 publish mutex 内 atomic_store 后释放锁，拷贝 notifier 并在锁外调用，异常吞掉；析构清空。初始构造无外部 notifier。
- `CLFAsyncTaskManager` observer（上一批）+ 此通知使 Hub dirty 能跟随真实 launch/终态，不替代既有 wake（Cancelled 也会清快照）。

### 2. CLFRepl Hub 生命周期 / UI 泵
- 新成员 `CLFActivityHub m_activityHub`、`m_activitySourceId`、`m_activityBarEnabled`、`m_activityPanelOpen`。
- 构造函数尾参 `bool activityBar=true`（默认 true，但只有 rich adapter 且 Hub 有 active 才显示；既有 legacy 无变化）；`main` 传 `config.m_ui.m_activityBar`。
- 构造时若 `m_subagents` 非空：以非拥有别名注册 `ICLFActivitySource`（main 保证 Manager 长于 Repl），立即 `pump()` 接受初始空快照。析构：清 Manager 的外部 notifier / Hub dirty notifier，再 unregister 源（在成员销毁前）。
- `run()`：设置 `m_subagents->setActivityChangedNotifier([this]{ m_activityHub.notifyChanged(id); })`；`m_activityHub.setDirtyNotifier([&screen]{ screen.PostEvent(Custom); })`。Renderer lambda 仅在 `isDirty()` 时 `pump()`（实际在 UI 主/渲染线程；拉原子共享指针/小向量，不持 Manager 任务锁）。Loop 后清 notifier/wake。空 Hub 或有 active 时 timer Custom 会驱动重绘/elapsed 更新。
- F2：`CLFRepl::toggleActivityPanel()` 仅 `m_viewAdapter` 存在（rich 新视图）时切换并返回 true；legacy/plain 返回 false。`CLFInputHandler` 在确认栏分支/F12 之后、拖选/字符路由之前处理 `Event::F2`（确认优先；与 Ctrl+O 各用独立 bool）。

### 3. CLFReplView 渲染（rich only）
- ActivityBar：`m_viewAdapter && m_activityBarEnabled` 且 `formatActivitySummary(hub.currentItems())` 非空 → 在 todoPanel 之后、progress/状态点之前插入一行 `  ⚡ 子代理 N · 后台任务 M  F2 查看`（青色 CyanLight）；无 active 隐藏空行。
- F2 面板：`m_activityPanelOpen && m_viewAdapter` 时显示标题 `  ● 活动任务（F2 关闭）`；空 items → `  没有正在运行的任务`（kActivityEmptyText）；非空 → `buildActivityPanel(items, steadyNowMs)` 的 8行上限/排序/净化/溢出行（复用前批纯函数），每行灰/dim。F2 再按关闭；不修改输入、不取消回合；面板只读取 Hub 当前聚合快照。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0（既有 getenv/未引用告警） |
| Activity 集成测试（扩写） | `.\bin\Debug\qa_CLFSubagentActivity.exe` | **PASS — 3 tests / 67 asserts**，exit 0（原2/53） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **83/83 passed，25.73s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增第3个测试 `Activity 外部通知：发布后锁外 notifier→Hub dirty；异常吞掉不影响任务/快照`：
- 设置 Manager external notifier 调 `hub.notifyChanged(id)`；launch 后 `notes>=1`、`hub.isDirty()==true`、pump 接受 activeCount1 后 dirty false；完成回调改为 throw `runtime_error`：Manager 吞掉，current() 仍收敛空、activeCount0，`hub.pump()` 即使无 dirty 也显示计数0，`takeCompletions` 仍返回1条。

## 三、真实 TTY CUA 冒烟（开发者，非正式 UI-M）

证据：`testCLFCode/ui_test/results/rich-activity-smoke-20261216/`（README + 4 张截图），Windows Terminal 新窗口 `CLFCode UI smoke8 activity`，NO_COLOR → rich color=off ASCII，local deepseek-flash：
1. 启动直接按 F2 → 面板 `● 活动任务（F2 关闭）` + `没有正在运行的任务`；无 active 无 ActivityBar。
2. 再按 F2 关闭；CUA 请求模型调用 `subagent`：description `activitycheck`，prompt 要子代理 `execute_command Start-Sleep -Seconds 8` 后回复 done，派发后父立即回复 dispatched。
3. 真实派发后底部出现青色 **`⚡ 子代理 1  F2 查看`**，父回合已完成但 bar 仍 active。
4. 活跃期间按 F2 → 面板出现 **`activitycheck · 运行中 · 6s`**，bar 仍显示。
5. 约 10s 后子代理实际完成（7911 tok）：既有完成通知 `↳ 子任务 activitycheck 完成…` 与 autoWake 父最终答复出现；**ActivityBar 自动消失**；仍开着的 F2 面板自动变为 `没有正在运行的任务`。
6. 再按 F2 关闭面板（确已消失），`/exit` 正常回 PowerShell、窗口关闭。

## 四、未做 / 偏差（不宣称）

- **无 `/tasks` 命令**；F2 仅 rich；`activity_bar=false` 配置未真实测试（仅参数接线）；plain 新渲染未接；Ctrl+O 与 F2 同开、确认/F12 与 F2 同按、选中拖选期间 F2、输入文字时 F2 保留等未真机。
- 只接 **Subagent** source；BackgroundShell/其他 source 未接（无后台任务分桶真数据）。无 observer 进度：F2 行只有 `运行中 · elapsed`，无 phase/step/iteration/steps/tokens/最近活动；无通知 tap/noticeId；完成通知仍为既有 legacy 路径。真实冒烟只有 1 子代理，未验证多 active 排序/8行溢出/50上限/`… 另有 N 项` 真显。
- ActivityBar 未在截图亮色主题等广泛环境验证；CUA NO_COLOR=1 但 FTXUI 显式 CyanLight 的 ⚡ 行可见。`/tasks`、多源注销、压力/取消 UI 清除另记待做。
- 其它缺口仍在：完整 DiffCard、plain、详情分区/复制/锚定、search/list facts、typed warnings/safeInput、BackgroundShell facts。无正式 UI-ACT/PRG 整条或阶段 PASS；90 项未整体回填；无人工 UI-M 签认。

## 五、下一步

`/tasks` 复用 Hub 投影；BackgroundShell ActivitySource；进度 observer/ACT 多任务与 activity_bar=false/plain；或完整 DiffCard/详情/plain。
