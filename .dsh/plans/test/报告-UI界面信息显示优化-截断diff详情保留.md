# UI 界面信息显示优化 — 截断 diff 的 Ctrl+O/verbose 使用完整 retained 详情

- **日期**：2026-12-25；基线 `dd00564`（v0.13.1）；本轮代码 `c4f9063`。
- **依据**：设计 v1.2 §13.2（详情显示后端为该结果保留的全部 diff 文本，不受普通视图 24/60 阈值；截断要标原因、不称完整原文）与测试 UI-DIF-04/06 的剩余缺口。接续 smoke54 发现：截断 diff 的 Ctrl+O 仍只旧 32 行显示裁剪 preview（head16+tail16+`其余169行`），未用上一批已引入的 `m_diffFullLines`。
- **范围**：仅 Projector 的详情选材分支 + 测试；不改 CLFDiff 算法/上限、不改 Renderer、不改 compact 的折叠/小 diff 认证规则。

## 实现

- `CLFUiProjector::onToolFinished` 的完整 diff 代码块重构：
  - 只要成功、`m_diffFullLines` 非空且样式数对齐，就按后端完整未裁剪预览构建 sanitized `fullDetail` lines（Added→Added tone、Removed→Removed、其他→Muted）与 `fullText`。
  - **`m_diffTruncated==true`**：compact 两 flag 保持 false（不认证小 diff、不折叠、标题依旧不显示精确 `+N -M`/hunk 计数）；但 `b.m_detailLines=fullDetail`、`b.m_copyText=fullText`，保留 `m_detailTruncated=true` 和 `后端截断` 原因。于是 Ctrl+O/verbose 显示 CLFDiff 实际 retained 的最多200渲染行（含顶部 reason 行），末尾仍由 Renderer 追加 `… 详情已截断（后端/显示上限）`。
  - **未截断**：维持上一批条件（added/removed 计数与完整预览逐项一致且 `C>24` 才认证折叠并覆盖详情）；C≤24 仍走原小 diff 路径。
  - `fullDetail` 为空 / 样式未对齐 → 保持旧路径回退，不把不可信完整行当详情。
- Store 既有 256KiB/块、8MiB/store 预算继续作用于 `m_copyText`；超限清 `m_detailLines` 并清除折叠 flag（上一批已加），不会越过预算。
- 不改 `buildDiffLines(preview,32)` 的 legacy/DiffPreview 32行显示裁剪；完整 retained 只用于新视图详情。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **21 tests / 343 asserts PASS**（335→+8）：真实 write_file 新建210行→m_diffTruncated、m_diffFullLines ≥200 行、比 m_diffLines 长、样式对齐、含 TRUNC-200 |
| `qa_CLFUiProjector` | **19 tests / 548 asserts PASS**（538→+10）：截断+full对齐→flags false、`m_detailTruncated=true`/reason`后端截断`、detailLines 25(合成)与 copyText含full-24；对齐缺失仍回退旧5条 |
| `qa_CLFViewRenderer` | **22 tests / 506 asserts PASS**（498→+8）：截断 detailed/verbose 含 row-00与row-24、无折叠提示、含`详情已截断`；compact不出现row内容 |
| `qa_CLFViewStore` | 13 tests / 251 asserts PASS（未改） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，13.84s**，exit 0；`CLFCode.exe --version` v0.13.1 |

## 真实 color-on smoke55（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-diff-trunc-retained-smoke-20261225/` README + 6 PNG。
- 自建新 WT 窗口/仅该进程移除 NO_COLOR/local deepseek-flash 默认配置；单行真实 prompt 模型仅调用一次 `write_file` 新建 `ui-trunc-smoke.txt` 为 `TRUNC-001..210` 共210行；读回210行/2100B，回复 `TRUNC_SMOKE_DONE`。
- 默认 compact 实际仍 `⚙ write_file ui-trunc-smoke.txt` → `✓ 新建 ui-trunc-smoke.txt`，无 `+N -M`/hunk 精确计数。
- Ctrl+O 首屏（底部）实际见 `181 + TRUNC-181` … `200 + TRUNC-200` + `… 详情已截断（后端/显示上限）`；不再有旧 `… 其余 169 行` 折叠导致只到185..200。滚动到顶部见 `⎿ rendered lines exceeded 200`、`@@ -1 +1 @@`、`1 + TRUNC-001`…
- 多屏滚动累计终端可访问文本：`TRUNC-001..200` 全出现 missing=0；中段 `TRUNC-091..113` 实际可见；旧 `其余 169 行` 不出现；`TRUNC-201` 不出现（磁盘210行但 CLFDiff retained 到200行，未伪造未保留内容）。
- `/exit` 正常返回 PowerShell；自建窗口关闭；进程0；scratch 已删；未触碰用户原隐藏窗口与两张未跟踪截图。

## 边界 / 未完成

- 真机只证 color-on/单文件新建/210行→保留200；3000源行与500KB截断原因仅算法自动覆盖，未真机；超 Store 256KiB 预算的 retained 详情未真机。
- 详情只到 CLFDiff 保留上限（仍可能截断），不称完整原文；全局60/多文件、plain、详情分区/复制/锚定、typed warnings/safeInput 等仍缺。整体目标 active，不标阶段 PASS。
