# UI 界面信息显示优化 — 大 diff 紧凑折叠第一阶段

- **日期**：2026-12-25；基线 `1901832`（v0.13.1）；本轮代码 `861e390`，文档同步 `bf2f6bd`。
- **依据**：已批准《设计-UI界面信息显示优化》v1.2 §13.2 / 测试 v1.0 UI-DIF-02（单文件 C>24 阈值）；保留用户 2026-12-17 直接修订的原数字行号/原行文本与 Added/Removed tone。未新增或修改批准文档；为已批准阈值的第一阶段实现，不是完整 DiffCard 或阶段 PASS。

## 目标与范围

- 原来 `write_file/edit_file` 的 UI 预览只来自 `buildDiffLines(preview)` 的 **32 行 head/tail 显示裁剪**；高信号小 diff（完整、计数对齐、C≤24）默认展开，C>24 只有标题 `+N -M`，看不到前 12/末 6，也不能证明预览完整以安全折叠。
- 本阶段只做：后端另给未经 32 行显示裁剪的完整预览事实；Projector 仅在完整无误时认证；Renderer 默认 compact 对 C>24 显示 `前12改动行 + … 折叠 F 行改动 · Ctrl+O 查看详情 + 末6改动行`，固定 `kDiffHeadChanged=12`、`kDiffTailChanged=6`、`F=C−18`；保留原行号文本/tone。**不改** 小 diff（≤24）既有显示、模型可见结果、diff 算法、LEGACY 32 行显示预览、详情预算硬上限。

## 实现

### 后端事实（CLFTypes / CLFCore）

- `CLFToolOutcomeMeta` 末尾追加 `m_diffFullLines` / `m_diffFullLineStyles`（只用于 UI 的完整未裁剪预览文本 + 后端 LineStyle 1 Added/2 Removed/3 Context）。沿用 `CLFDiff` 200 渲染行/3000 源行/500KB 上限；`CLFDiffStats.truncated` 时仍写 `m_diffTruncated=true`，不认证完整。
- `CLFToolExecutor::buildDiffLines(preview, maxDisplayEntries=32)` 增加参数；`maxDisplayEntries==0` 不做 head/tail 裁剪。`PreparedCall` 追加 `previewFullDiffLines = buildDiffLines(preview,0)`；既有 `previewDiffLines=buildDiffLines(preview)` **保持 32 行旧行为**供 legacy/DiffPreview 使用。成功写工具时把未裁剪版本复制到 outcome meta。

### Projector / View contract（CLFView）

- `CLFViewBlock` 追加 `m_compactDiffFolded=false`（紧邻小 diff `m_compactDetailVisible` 语义独立）；`CLFViewStore::sameBlock` 纳入，单块/全 store 详情预算裁剪或清 copyText 时清除该 flag，防止折叠引用已丢弃的详情。
- `CLFUiProjector::onToolFinished`：仅当 `Success && !m_diffTruncated && full 样式数与文本对齐 && 完整预览 Added/Removed 逐项计数==后端 m_diffAdded/m_diffRemoved && totalChanged>24` 时，置 `m_compactDiffFolded=true`，`m_detailLines` / `m_copyText` 改用完整未裁剪预览（逐行 `sanitizeUntrusted` 后）。不满足（截断、样式缺、少一行、C≤24）回退旧 `m_diffLines` 路径；旧生产者没有 `m_diffFullLines` 时行为不变。
- 说明：本轮大 diff 折叠只挑选 Added/Removed 行（按设计 §13.2 普通视图不显示 context/hunk header），但保留每行原本的数字行号文本与红绿 tone；原小 diff≤24 路径仍按用户要求显示原有带行号 context/tone。

### Renderer（CLFTUI）

- 新增静态 `compactFoldedDiff(detailLines)`：收集 Added/Removed 行；C≤24 原样返回（正常由 Projector 走旧 flag），C>24 返回前 12 个改动行、`CLFViewLine{"… 折叠 " + F + " 行改动 · Ctrl+O 查看详情", Muted}`、末 6 个改动行；不取半行、不改文本/tone、不重复。
- compact 分支：`m_compactDetailVisible` 原小 diff 逻辑不变；`m_compactDiffFolded` 走 `compactFoldedDiff`。detailed/verbose 仍直接渲染完整 `m_detailLines`（此路径现在是未裁剪事实），没有折叠提示，仍受 Store 256KiB/块、8MiB/store 预算与 `… 详情已截断` 标记。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **21 tests / 320 asserts PASS**（20/309 → +1/+11）：真实 write_file C=40 新增，`m_diffFullLines>32`、样式对齐、40 个 Added 均含最后一行；旧 `m_diffLines` 更短保持显示裁剪 |
| `qa_CLFUiProjector` | **18 tests / 521 asserts PASS**（17/497 → +1/+24）：完整 C=25 认证折叠并改用完整详情；C=24 走旧小 diff；截断/样式不齐/少一行不认证、回退旧预览 |
| `qa_CLFViewRenderer` | **22 tests / 498 asserts PASS**（21/412 → +1/+86）：C=25→前12 + `折叠7` + 末6、共18行；折叠行/尾行 tone、原行号文本、顺序；detailed/verbose 全25无折叠提示；C=24 全显；不完整/截断仅标题 |
| `qa_CLFViewStore` | **13 tests / 251 asserts PASS**（13/249 → +2）：超预算清 detailLines 时 `m_compactDiffFolded=false` |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，20.29s**，exit 0；`CLFCode.exe --version` = v0.13.1 |

- 开工前核验：首次全量 84/85（仅历史非 UI 间歇 `qa_CLFAsyncTaskManager`），隔离复跑 PASS、再全量 85/85 14.68s；改动后全量 85/85 20.29s。该间歇根因未修，不称稳定。
- 未执行正式 UI-M/golden/90 项，无阶段 PASS 回填。

## 真实 color-on smoke52（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-big-diff-fold-smoke-20261225/` README + 5 PNG（其中默认与切回同 hash）。
- CUA 新建自建 Windows Terminal 窗口 → 该进程移除继承 `NO_COLOR` → local deepseek-flash v0.13.1 默认 rich color-on。scratch `ui-big-diff-smoke.txt` 先 3 行 HEADER；单行真实请求只调用一次 `write_file` 重写为原 3 行 + `BIG-DIFF-01..25`。模型真实调用 `write_file` 成功，结果标题 `✓ write_file ui-big-diff-smoke.txt · +25 -0 · 1 hunk`，回复 `BIG_DIFF_DONE`；读回 28 行。
- **默认 compact**：绿 Added 行 4..15（BIG-DIFF-01..12）、Muted `… 折叠 7 行改动 · Ctrl+O 查看详情`、绿 Added 行23..28（BIG-DIFF-20..25）；中间 7 个改动行 BIG-DIFF-13..19 不显示；动作行/绿结果行/绿 diff 保留；无重复灰统计。
- **Ctrl+O**：`⎿ +25 -0 in 1 hunk`、`@@ -1 +1 @@`、原行号 context 1..3、全部 25 个 Added 行 4..28；手动滚动累计文本中 25 个 `BIG-DIFF-xx` 全出现，无 `折叠` 提示。再次 Ctrl+O 恢复折叠，截图与默认同 SHA-256（C47E86BA014BCBA2 前缀）。
- `/exit` 正常保存返回 PowerShell，自建窗口关闭，CLFCode 进程 0；scratch 已删，未触碰用户两张未跟踪截图和原有窗口。

## 边界 / 未完成

- 真机仅单文件单 hunk 纯新增 C=25 color-on；C=24、Added+Removed 混合、多 hunk、C 远大于 25、NO_COLOR/窄窗没有真机，仅自动。
- **未做** §13.2 的全局 60 已渲染改动行/多文件预算（UI-DIF-03；当前 write_file/edit_file 单调用单文件，本轮未实现跨文件数组）；create/delete/binary、hunk 级导航、24/12/6 全局组合、完整 DiffCard、复制/锚定等仍未完成。
- 大 diff 详情更完整但仍来自 `CLFDiff` 200 渲染行上限（截断时标记）；不是“完整原文”。旧 32 行预览仍供 legacy DiffPreview 使用，未改。
- 整体目标未完成 active，不标 complete/阶段 PASS。
