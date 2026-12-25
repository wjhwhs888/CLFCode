# UI 界面信息显示优化 — m_factsComplete 域事实齐全标志

- **日期**：2026-12-25；基线 `13e350b`（v0.13.1）；本轮代码 `adc1085`。
- **依据**：设计 v1.2 §13.1 `CLFToolOutcomeMeta.m_factsComplete`（false=统计/明细不完整，UI/消费者不得据此补造）。此前该字段在 handler 成功路径一直保持默认 false，使「已有完整域事实」与「没有 facts」无法区分。
- **范围**：仅 `CLFCore/CLFToolExecutor.cpp` 在最终 outcomeMeta 上派生标志 + 断言；不改 Projector/Renderer/显示文案/UI 行为（现有 Projector 仍按各字段可用性省略），不新界面 CUA。

## 实现

- 在 `finalize` 的 handler 成功 (`toolOk && m_outcome==Success && !pc.isCuaTool`) 路径、所有 enrich 与 diff meta 之后派生：
  - `execute_command`：stdout/stderr 行数均 ≥0；
  - `read_file`：`m_readContentKnown && m_readReturnedLineCount>=0`；
  - `search_content`：命中行/文件统计均 ≥0 且 `m_searchCountsComplete`（部分结果不称 complete）；
  - `list_directory`：entryCount≥0 且 `m_listCountsComplete` 且 `!m_listTruncated`；
  - `web_fetch`：`m_webResponseKnown && !m_webTruncated`；
  - `todo_write`：`m_todoKnown`；
  - `write_file/edit_file`：added/removed 均≥0 且 `!m_diffTruncated`；
  - `run_command_background`：`m_bgLaunchKnown`。
  - 其它工具/失败/取消/fallback/CUA 不在此处置真（保持既有 false），不猜完整。
- 本轮未让 Projector 以 `m_factsComplete` 作为显示 gate；仍是已有细粒度 flags 驱动，避免行为回归；该字段可被后续消费者使用。属于契约/元数据补齐，不是阶段 PASS。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **23 tests / 390 asserts PASS**（386→+4）：危险命令成功→m_factsComplete true；web_fetch成功→true；write_file 40行未截断完整→true；210行截断→false |
| 其它 UI 相关 | UiProjector20/563、Renderer22/507、ViewStore13/251、ViewTerminalAdapter 仍 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，12.79s**，exit 0；`--version` v0.13.1 |

## 边界 / 未完成

- 仅成功 handler 路径派生；CUA/fallback 保持 false（原行为）；个别域（搜索部分结果、list truncated、web truncated、diff截断）按严格口径为 false。未真机（无可见 UI 变化，未重复 CUA）。
- 未做全局60/多文件、plain、详情复制/锚定等；整体目标 active，不标阶段 PASS。
