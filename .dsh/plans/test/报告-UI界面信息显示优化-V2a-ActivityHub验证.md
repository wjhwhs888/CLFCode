# UI 界面信息显示优化 — V2a Activity 合同与 Hub 验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `63bb97a`（V1-C 详情预算）
- **依据**：设计 v1.2 §13.5（Active-only 快照、epoch/revision 接受规则、phase 闭合枚举、无锁 current）；测试 v1.0 UI-ACT-01..05 的纯合同/Hub oracle（ACT-06..11 及 Progress 标签/真实 source 未做）
- **状态**：**`CLFActivity.hpp` 合同 + `CLFActivityHub` 聚合/epoch/revision/dirty 唤醒已实现并通过新增自动化；未接任何真实 Manager source、未接 ActivityBar/F2//tasks，非 V2/V3 阶段验收。**

## 一、实现

### 1. `src/CLFTypes/CLFActivity.hpp`（新，§13.5 冻结版）
- `CLFActivityKind {Subagent, BackgroundJob}`；
  `CLFActivityStatus {Queued, Running, Finishing}`（仅 active；终态不在快照/枚举）；
  `CLFActivityPhase {Unknown, Starting, WaitingModel, ExecutingTool, Finalizing}`（闭合枚举，替代旧字符串 phase）。
- `CLFActivityProgress { m_phase=Unknown; m_currentStep; m_iteration=-1; m_completedSteps=-1; m_totalSteps=-1; m_tokens=-1; m_lastActivityAtMs=-1; }`（未知用 -1/空/Unknown）。
- `CLFActivityItem { m_id; m_kind; m_name; m_status=Running; m_startedAtMs=-1; optional<CLFActivityProgress> m_progress; }`（无 m_endedAtMs/终态保留）。
- `CLFActivitySnapshot { uint64_t m_epoch=0; uint64_t m_revision=0; vector<CLFActivityItem> m_items; }`。
- `ICLFActivitySource::current() const -> shared_ptr<const CLFActivitySnapshot>`（只读；provider 以原子 shared_ptr 无锁读取；不持 Manager 锁）。

### 2. `src/CLFView/CLFActivityHub.hpp/.cpp`（新，clf_view 纯内存层）
- `registerSource(shared_ptr)` 返回稳定 `SourceId`（单调、永不复用；null 返回 0）、`sourceCount`、`unregisterSource(id)`、`clearSources`。
- 每源 `Entry {id, source, hasAccepted, lastEpoch, lastRevision, acceptedSnapshot}`；接受规则 `accepts`：
  - 首次快照（含 rev0）接受；
  - 新 epoch（> lastEpoch）无条件全量替换（即使 revision 更小/为0 reset 空快照）；
  - 同 epoch 仅严格更大 revision 接受；同/旧 revision 丢弃；
  - 旧 epoch 任何 revision 均忽略（迟到指针/回调不复活旧项）。
- `pump()`（UI 泵线程）：
  1. `dirty.exchange(false)`；
  2. 锁内复制 source 指针列表 → **锁外**调用各 `source->current()`（异常吞掉跳过源）；
  3. 锁内按 id 找仍注册项（pump 期间 unregister 的跳过），接受则深拷贝小快照并更新 lastEpoch/lastRevision；
  4. 有接受则 `rebuildLocked()`：聚合 items 按注册顺序 + 各源 items 顺序；`aggregate.m_revision++`；返回 bool 是否接受。
  - 不调用 Manager 的持锁 snapshot()；不把状态写会话/模型。
- 只读查询：`aggregate()` / `currentItems()` / `activeCount()` / `activeCount(kind)`（线程安全拷贝/计数）。
- dirty/wake：
  - `notifyChanged(id=0)`：线程安全置 dirty；在 `notifierMutex` 内**只拷贝回调**，锁外调用；异常全吞；回调可重入 notify/setDirtyNotifier/sourceCount 不死锁。
  - `consumeDirty()` exchange(false)、`isDirty()`、`setDirtyNotifier(cb)`、`clearDirtyNotifier()`。
  - unregister/clearSources 置 dirty 并立即重建聚合（终态删除在该请求后立即可见，下次 pump 不再有旧项）。
- `rebuildLocked()` 目前不做 ≤50 截断/总数附加；聚合 revision 在每次接受/注销重建时递增（即使 items 为空→空）。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 新 Activity 合同/Hub 测试 | `.\bin\Debug\qa_CLFActivityHub.exe` | **PASS — 6 tests**（本次 935 asserts；并发循环内断言数随调度略有变化），exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **80/80 passed，11.73s**，exit 0（原 79 + 新 1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFActivityHub` 覆盖：
- 合同默认：active-only 状态枚举序、phase Unknown..Finalizing、未知 -1/空/optional 缺省、snapshot 默认 0/空。
- **UI-ACT-01**：首次 rev0 接受；同 epoch rev3 接受更新聚合/计数；旧 rev2/同 rev3 晚到忽略且聚合 revision 不增；另一 source rev0 独立接受、计数分桶正确。
- **UI-ACT-02**：epoch1 rev5 活跃→epoch2 rev0 空全量替换清旧→epoch2 rev1 新项；旧 epoch1 rev999 忽略不复活；epoch2 rev0 迟到忽略；聚合 revision 保持。
- **UI-ACT-03**：A/B 交错同业务 id 不跨源冲突（按 source 隔离）；unregister B 只清 B 项、聚合 revision+1、dirty=true、consumeDirty 恰一次；再 pump 不复活 B；A 后续新快照正常；重复注销 no-op。
- **UI-ACT-04**：原子 shared_ptr 旧指针内容保持旧不可变；并发 writer 发布 300 个递增 revision 快照 + 主线程循环 pump：每个 seen marker 单调不回退，join 后立即 pump 收敛到唯一 rev300，再次 pump 无变化。
- **UI-ACT-05**：notifier 锁外重入 notify 一次（calls==2，可锁内查询 sourceCount 无死锁）；1000 次 notify dirty 合并 consume 恰一次；回调抛异常被吞且 dirty 仍置位；源发布删除终态后的快照→notify→pump 前聚合仍是旧已发布，pump 后计数=0；clearSources 清空。

## 三、未做 / 偏差（不宣称）

- **没有任何真实 provider 接入**：Subagent Manager 未实现 `ICLFActivitySource`（原子发布/epoch/reap/reset），BackgroundShell/未来 Job Manager 未接；无 observer 进度采集；`current()` 的源实现/线程压力/析构晚到（ACT-10）未测。
- **无 UI**：无 ActivityBar、F2 展开、`/tasks`、运行计数、elapsed/age、progress 冻结词表（Queued→排队中 等）、tokens ≈k 十进制截断、步数合法条件、ASCII 短标签净化（PRG-01/02）、8行排序/溢出提示（ACT-08）；presentation 未实现。
- 无类型化 subagent 通知 tap/`SubagentNotice`/noticeId（ACT-09/11）、历史 resume 通知一次；无 V2/V3 真数据验收。
- Hub 当前聚合不强制 ≤50 active/总数附加；进度字段仅是合同，无格式化/时钟 clamp 函数；`m_dirty` 仅 bool（高频唤醒回调仍被逐次调用，只保证状态合并，不合并回调调用）。
- V1-C 既有缺口仍在：详情未分区/无专用复制/无滚动锚定、plain renderer 未接、DiffCard 未做、search/list/web stats、typed warnings、safeInput 未填。
- 无正式 UI-ACT/PRG 整条/阶段 PASS；90 项未整体回填；无人工 UI-M 签认。

## 四、下一步

把 Subagent Manager / BackgroundShell Manager 接成只读 ActivitySource（原子发布/epoch/终态移除/新 Manager reset），再接 Hub + 活动条/F2//tasks + Progress 冻结词表；或者补齐 V1 的 DiffCard/plain/详情。保持每步可回退。
