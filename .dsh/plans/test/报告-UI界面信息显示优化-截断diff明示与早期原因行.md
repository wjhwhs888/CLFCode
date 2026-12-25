# UI 界面信息显示优化 — 截断 diff 结果行明示「已截断」与早期截断原因行

- **日期**：2026-12-25；基线 `3dbbec4`（v0.13.1）；本轮代码 `e898eb7`。
- **依据**：设计 v1.2 §13.2 / 测试 UI-DIF-04（截断不显示精确计数、详情标截断原因）。接 smoke54/55：截断时标题仅省略计数但无「截断」文字；且 >3000源行或 >500KB 时 CLFDiff 直接返回空 diff、`buildDiffLines` 产出的后端原因摘要行因 `previewHasDiffLines=false` 被 finalize 丢弃，详情无法显示原因。
- **范围**：后端原因行传递 + Projector 标题/截断标记；不改 diff 算法/阈值、details 保留/折叠规则、Renderer。

## 实现

- `CLFToolExecutor.cpp` finalize：写工具成功且 `pc.previewHasDiffLines || !pc.previewDiffLines.empty()` 才复制 m_diffLines/m_diffLineStyles 与 m_diffFullLines/m_diffFullLineStyles。>3000源行/>500KB 时 `previewHasDiffLines=false` 但 `buildDiffLines` 仍产出「`  ⎿  file too large (...), diff skipped`」原因行，现在会进入两端 meta，供后续详情显示。
- `CLFUiProjector::onToolFinished`：成功且 `meta.m_diffTruncated` 时在结果行追加 ` · 已截断`，同时设置 `m_detailTruncated=true`、`m_detailTruncateReason="后端截断"`（即使没有任何 diff 行也生效）。已有 `!m_diffTruncated` 的精确计数分支不变，所以不会显示 `+N −M`/hunk 数字。
- 截断且样式对齐的完整 retained 详情逻辑沿用上一批（Ctrl+O/verbose 最多200 retained 渲染行；compact 两 flag 仍 false）。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **21 tests / 350 asserts PASS**（343→+7）：真实 write_file 新建3001行→m_diffTruncated、added0/removed0、m_diffLines 与 m_diffFullLines 非空且含「3000」原因摘要 |
| `qa_CLFUiProjector` | **19 tests / 553 asserts PASS**（548→+5）：截断full块标题含 ` · 已截断`；无 diff 行截断→`✓ write_file big.txt · 已截断`+detailTruncated/reason |
| `qa_CLFViewRenderer` | **22 tests / 507 asserts PASS**（506→+1）：截断 compact 无row内容且含「已截断」；详细/verbose仍完整 retained 无折叠 |
| `qa_CLFViewStore` | 13 tests / 251 asserts PASS（未改） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，25.29s**，exit 0；`CLFCode.exe --version` v0.13.1 |

## 真实 color-on smoke56（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-diff-trunc-title-smoke-20261225/` README + 2 PNG。
- 自建 WT 新窗口/仅该进程移除 NO_COLOR/local deepseek-flash 默认配置。单行 prompt 真实让模型只调用一次 `write_file` 新建 `ui-trunc-smoke.txt` 210行 `TRUNC-001..210`；模型真实调用成功，PowerShell 读回210行。
- 默认 compact 实际 `⚙ write_file ui-trunc-smoke.txt` → `✓ 新建 ui-trunc-smoke.txt · 已截断`：明示截断，无精确 `+N -M`/hunk 数字。Ctrl+O 首屏仍见 `181 + TRUNC-181`…`200 + TRUNC-200`+`… 详情已截断（后端/显示上限）`，完整 retained 未回退旧32行。
- `/exit` 正常回 PowerShell；自建窗口关闭；进程0；scratch 已删。

## 边界 / 未完成

- 真机仅210行 `rendered lines exceeded 200` 的标题明示+详情不回退；3000源行/500KB 早期截断的原因行传递仅由自动测试（真实 write_file 3001行）覆盖，未真机（模型输出超大文件不现实），500KB 分支未真机。
- 仍然只是边界/提示改进，不改变截断详情最终上限；全局60/多文件、plain、详情分区/复制/锚定、typed warnings/safeInput 等仍缺。整体 active，不标阶段 PASS。
