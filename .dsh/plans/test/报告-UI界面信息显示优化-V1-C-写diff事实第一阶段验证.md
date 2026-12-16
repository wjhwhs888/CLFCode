# UI 界面信息显示优化 — V1-C 写操作 diff 事实与摘要第一阶段验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `a4a45c6`（V2a ActivityPanel）
- **依据**：设计 v1.2 §13.1（写操作操作/路径/diff 计数/安全明细事实）、§13.7（DiffCard 后续定界）；测试 v1.0 UI-FACT/VIEW 的写操作首段
- **状态**：**后端成功写操作已填充 diff 计数/截断/安全预览文本事实；Projector 在 rich 标题显示 `+A -R · N hunk`，Ctrl+O/verbose copyText 改用 diff 预览文本。** 这是最小第一阶段，不是完整 DiffCard（无 24/12/6/60 阈值、无 hunk 折叠/展开、无真实 TTY 冒烟），不宣称阶段/UI-M 验收。

## 一、实现

### 1. 域事实 `CLFTypes/CLFToolFacts.hpp` `CLFToolOutcomeMeta` 末尾追加
- `int m_diffAdded=-1; m_diffRemoved=-1; m_diffHunks=-1;`（未知/不适用 -1）
- `bool m_diffTruncated=false;`
- `std::vector<std::string> m_diffLines;`（后端已生成的安全预览文本行，含摘要行、无 ANSI 码；projector 再 `sanitizeUntrusted`）
- 仅 `ToolExecutor::finalize` 成功 handler 路径、`pc.isWriteTool && pc.previewHasDiffLines` 时从 `PreparedCall` 的 preview 统计/行填充。失败/fallback/无预览保持 -1/空/false（不猜）。

### 2. `CLFUiProjector::onToolFinished`
- 标题摘要（仅 `Success && !m_diffTruncated && added/removed>=0 && added+removed>0`）：
  `… · +A -R · N hunk` / `N hunks`（hunks≤0 则省）。
- **截断预览不显示精确计数/hunk**（`m_diffTruncated=true` 时保持基础 `✓ write_file(path)`；旧 legacy displayResult 文案未改）。
- 成功且 `m_diffLines` 非空：逐行 `CLFViewText::sanitizeUntrusted` 以 `\n` 连接写入 `block.m_copyText`（overrides 原始 JSON summary；raw JSON 不再出现在 detailed/verbose）；`m_detailTruncated=meta.m_diffTruncated` reason=`后端截断`。
- 无 diff 预览文本的成功工具仍走原 `ev.m_summary` 净化 copyText（`if (!ev.m_summary.empty() && b.m_copyText.empty())`）。
- compact `lines` 仍空，不把 diff 全文常驻普通转录；`CLFViewStore` 既有 256KiB/块、8MiB/store 详情预算与 Renderer `… 详情已截断（后端/显示上限）` 自动适用。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 新 Projector 测试（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 12 tests / 413 asserts**，exit 0（原 11 tests，新增 write diff 用例） |
| 相关回归 | `qa_CLFToolExecutor` 15 tests/175 asserts；`qa_CLFViewTerminalAdapter` 6 tests/58 asserts | PASS，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **82/82 passed，34.85s**，exit 0（耗时较上批高，可能系统负载；全部通过） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增 `qa_CLFUiProjector` 用例：写操作成功完整预览（added2/removed1/hunks1/diffLines 含中文/ESC/上下文/raw JSON summary）→ 标题 `✓ write_file src/a.cpp · +2 -1 · 1 hunk`；compact lines 空；copyText 含 `＋新行`/`-旧行`/摘要行、ESC 被净化为字面转义、不含 `RAWJSON`、未截断。截断预览 added5/removed3/hunks2→标题不含 `+5`/`hunk`，copyText 仍含已留存 `+partial only`，不含 raw JSON，`m_detailTruncated=true`、reason=`后端截断`。

## 三、未做 / 偏差（不宣称）

- **无真实 TTY 写操作冒烟**：本轮未让模型执行写文件；后端从真实 PreparedCall 填字段只经编译/既有 ToolExecutor 回归，没有新增端到端运行时断言逐字段验证填充（Projector 用合成 outcomeMeta 验证）。
- **不是完整 DiffCard**：未实现设计 24/12/6/60 阈值显示、逐 hunk 折叠/展开、added 绿/removed 红 token、完整 file reference/复制去装饰、详情内分块专用标题；当前仅 compact 摘要数值 + Ctrl+O/verbose 原始预览文本行（含后端旧格式缩进/前缀，Muted 显示）。
- 预览文本来自既有前后对比预览（仅部分写操作/已脱敏/可能后端截断），不是完整重算的最终 diff 事实；`m_factsComplete` 仍未由本阶段置真；未处理 rename/delete/binary 等操作摘要。
- 详情/verbose 仍非最终分区详情，专用复制/滚动锚定未做；plain、Activity 真实 source/UI、其他工具 stats、typed warnings/safeInput 未做。
- 无正式 DiffCard/DET/FACT 整条或阶段 PASS；90 项未整体回填；无人工 UI-M 签认。

## 四、下一步

完整 DiffCard（阈值/折叠/颜色/copyText 去装饰）与真实写工具端到端冒烟；或真实 ActivitySource + 活动条/F2//tasks；或 plain renderer/详情分区。
