# UI 界面信息显示优化 — CLFDiff 200 渲染行截断边界误标修复

- **日期**：2026-12-25；基线 `e510c9d`（v0.13.1）；本轮代码 `8c5b3d1`。
- **依据**：已批准设计 v1.2 §13.2（CLFDiff 200 渲染行/3000 源行/500KB 上限，触界必须 `factsComplete=false` 并给原因，不能把已完整显示的内容误称截断）与测试 UI-DIF-04（边界及其内侧对照）。属 DiffCard 剩余边界；无新设计。

## 根因与修复

- 根因：`CLFCapabilities/FileOps/CLFDiff.cpp computeDiff` 在 `renderedLines >= 200` 且 `k+1<totalRaw` 时，不判断后面是否还有 `keepFlag=true` 的可渲染行，就追加 `... (N lines omitted)` 并置 `stats.truncated=true`。若 200 行已完整覆盖全部可渲染行（后面只是不参与渲染的未变更 raw 行），会得到 `... (0 lines omitted)` 的误报。
- 修复：命中 200 后先统计后续 `keepFlag` 的 `skippedLines`；`skippedLines==0` 时 `continue`（不标截断、不追加 marker）；`skippedLines>0` 才按原逻辑追加省略 marker、置 `truncated=true` 并断出。
- 不改变正常 diff 行生成/统计/阈值；`maxRenderedLines=200`、源行 3000/字节 512000 的原有硬边界保持不变。附带修正本轮在 `qa_CLFCapabilities` 的 S6b 回归覆盖。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| 新增 S6b 在修复前 | 15 tests / 91 asserts，**2 failed**（`!truncated` 与 `!zeroOmitted`），复现 0 lines omitted 误报 |
| 修复后 `qa_CLFCapabilities` | **15 tests / 94 asserts PASS**（14/78 → +1/+16） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，17.38s**，exit 0；`CLFCode.exe --version` = v0.13.1 |

S6b 覆盖：恰好 `500*1024` 字节（同内容）不截断；多 1 字节→`truncated` 原因含 500KB、空结果；恰好 3000 源码行不截断；多 1 行→`truncated` 原因含 3000、空结果；1000 行文件只改 100..194 共 95 行→Added/Removed 各95、hunks1、可渲染行恰200并接大量未变更行→`!truncated`、无 `0 lines omitted`；改 96 行→可渲染202行→`truncated` 且 `2 lines omitted`。

## 真实 color-on smoke54（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-diff-trunc-boundary-smoke-20261225/` README + 3 PNG。
- 自建 Windows Terminal 新窗口、该进程移除 NO_COLOR、local deepseek-flash 默认配置。单行真实请求要求只调用一次 `write_file` 新建 `ui-trunc-smoke.txt` 为 `TRUNC-001..TRUNC-210` 共210行；模型真实调用，PowerShell 读回 210 行/2100 字节正确。
- 默认 compact 实际 `⚙ write_file ui-trunc-smoke.txt` → `✓ 新建 ui-trunc-smoke.txt` **无 +N −M/hunk 精确计数**（统计截断），无伪造完整数。
- Ctrl+O 实际顶部 `⎿ rendered lines exceeded 200`、`@@ -1 +1 @@`、`1 + TRUNC-001`…；下部 `… 其余 169 行`、`185 + TRUNC-185`…`200 + TRUNC-200`、`… 详情已截断（后端/显示上限）`。
- `/exit` 正常返回 PowerShell，自建窗口关闭，CLFCode 进程 0，scratch 已删；未触碰用户原隐藏窗口与两张未跟踪截图。

## 边界 / 未完成

- 真机只证明 >200 行截断时不显示精确计数并显示原因/截断标记；恰好 200 行不误标仅由纯算法自动测试覆盖（构造该输入的模型提示成本高）。
- 真机截图也显示**截断详情仍是旧 32 行显示裁剪 preview**（head/tail 16 + 其余169行），不是后端 retained 的全部200行；设计 UI-DIF-04/06 的完整详情保留仍属后续缺口。
- 本轮为小范围边界修复，不新增阶段 PASS；完整 DiffCard/plain/复制锚定等仍缺，整体目标 active。
