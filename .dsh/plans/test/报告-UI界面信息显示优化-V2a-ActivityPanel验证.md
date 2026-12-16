# UI 界面信息显示优化 — V2a Activity 面板排序/行投影纯函数验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `77d8897`（V2a ActivityText）
- **依据**：设计 v1.2 §13.5；测试 v1.0 UI-ACT-08 的纯投影部分（排序/最多8行/精确溢出提示/空态文本/净化名称）
- **状态**：**`CLFActivityPanel` 纯函数已实现并通过新增自动测试；未接 F2 键、`/tasks`、活动条、真实 ActivitySource，不宣称 UI-ACT-08 整条/阶段验收。**

## 一、实现（`src/CLFView/CLFActivityPanel.hpp/.cpp`，clf_view 纯函数）
- `kActivityEmptyText = "没有正在运行的任务"`；`kActivityPanelDefaultRows = 8`。
- `orderActivityItems(items)`（返回副本，不改输入）：
  - Running 状态优先；
  - 同组按 `m_startedAtMs` 升序；未知 `-1`（或负）排已知之后；
  - 同值 `std::stable_sort` 保持原注册/snapshot 顺序。
- `buildActivityPanel(items, nowMs, maxRows=8)` → `CLFActivityPanel { m_totalActive, m_hiddenCount, m_lines }`：
  - `m_totalActive` = 输入 active-only 项总数（不因显示上限丢失）；
  - 前 `min(maxRows,total)` 项各一行：`<净化 name 或回退 id 或 "任务"> · <formatActivityLine>`（状态/耗时/可得 phase/轮次/合法步数/tokens/最近活动，未知省略）；
  - `name`/回退 `id` 用 `normalizeActivityShortLabel(...,40)`：控制/双向/中文→`?`，ASCII≤40；
  - 超出 → 恰一条 `… 另有 N 项（/tasks）`（N=total−shown，`m_hiddenCount` 同值）；
  - 空输入 → `m_lines` 空、total/hidden=0（调用方按 `kActivityEmptyText` 显示空态）。
- 纯函数无时钟/I/O；`nowMs` 由调用方注入。绝无百分比/ETA/自造总数。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 新 ActivityPanel 测试 | `.\bin\Debug\qa_CLFActivityPanel.exe` | **PASS — 4 tests / 43 asserts**，exit 0（首次运行一条测试期望耗时写错：1900ms 向下取整=1s，修正 test 后通过，非实现改动） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **82/82 passed，16.47s**，exit 0（原81+新1；上一批的 CUA Win32 偶发本批未复现） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增 `qa_CLFActivityPanel` 覆盖（4 tests）：
1. 7 项混合：A Running300、B Running100、C Queued50、D Finishing200、E Running100、F Running−1、G Queued100 → 稳定序 `B,E,A,F,C,G,D`；同值 B/E 保原序；未知 Running 排已知 Running 后；非 Running 也按 start 升序；输入副本未改。
2. 10 Running（start 倒序 1100..1900），now=3000 默认8行 → total=10、hidden=2、lines=9；末尾精确 `… 另有 2 项（/tasks）`；前8行 job-9..job-2 依 start 升序；各行含 `运行中 · 1s`（1900ms 截断秒=1s）；溢出行非第9条任务。
3. maxRows=3 → 3项+`… 另有 7 项（/tasks）`；maxRows=0 → 仅 `… 另有 10 项（/tasks）`；maxRows=10 → 10 真任务行无溢出；空 → lines 空 total/hidden0，空态常量精确。
4. 行净化：name 含 ESC/U+202E/中文 → 前缀 `?[31m??` 无原文，` · 运行中 · 4s`；空 name 回退 `id-fallback · 排队中 · 3s`；id/name 都空 → `任务 · 收尾中 · 2s`。

## 三、未做 / 偏差（不宣称）

- **无任何 UI 接线**：F2 展开/再次 F2 关闭、`/tasks` 命令（纯文本同投影只读）、ActivityBar 显示/隐藏、`activity_bar=false`、plain 模式抑制、输入/确认/F12 不被打断、Ctrl+O 与 F2 相互独立均未实现/实测。
- **无真实 ActivitySource**：Subagent Manager/BackgroundShell 未发布 `CLFActivitySnapshot` 到 Hub；本批仅纯函数，不能证明真实计数/终态删除、通知 tap（ACT-09..11）。
- maxRows=0 行为是实现边界（只显示溢出提示），不是设计 oracle；未知 start 的排序位置（排已知之后）也是实现选择。
- 冻结词表排印沿用 ActivityText 的实现选择；没有正式 UI-ACT-08/PRG 整条 PASS；其他 V1/V2 缺口仍在（ActivityBar/Progress 实显、plain、DiffCard、详情分区/复制/锚定、其它工具 facts）。90 项未整体回填；无人工 UI-M 签认。

## 四、下一步

接真实只读 ActivitySource（原子发布/epoch/终态移除）→ 在 `CLFReplView` 接活动条与 F2 面板、给 `/tasks` 同投影；或继续 V1 DiffCard/plain/详情。
