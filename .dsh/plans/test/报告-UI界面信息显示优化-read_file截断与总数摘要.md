# UI 界面信息显示优化 — read_file 部分读取的总数推导与「共 N 行 / 已截断」

- **日期**：2026-12-25；基线 `e340788`（v0.13.1）；本轮代码 `64e98d5`。
- **依据**：已批准设计 v1.2 §13.1（`read_file` 实际返回起止行、returnedLineCount、可选 totalLineCount、sizeBytes、truncated；总数未知不显示、不造）。原 `enrichReadFileFacts` 只在 `offset<=0&&limit<=0` 才给 totalLineCount，offset-only 读到 EOF 时总数本可确定却仍 -1；`m_readTruncated` 只在 offset>0 时兜底 true（limit-only 可能漏）。Projector 的 read_file 标题也完全没用 `m_readTruncated`。
- **范围**：`CLFCore/CLFToolExecutor.cpp enrichReadFileFacts` + `CLFView/CLFUiProjector.cpp` read_file 标题 + 测试。不改 handler、不改模型可见 JSON、不改分类器。

## 实现

- `enrichReadFileFacts`：当 `returned>0 && (limit<=0 || returned<limit)` 时，实际已读到 EOF → `m_readTotalLineCount = startIdx + returned`（含 offset-only/limit 大到超过文件尾；也含 offset=0 的完整读取）。`returned==limit` 时可能还有后续行，总数保持 -1（未知不造）；`returned==0` 且 offset 越界不造 total。`m_readTruncated = total>=0 ? returned<total : offset>0`。
  - offset=1 无 limit 读 5 行文件→返回4、total5、truncated true。
  - limit=10 读 5 行文件→returned5<10、total5、truncated false。
  - offset=1 limit=2 returned=2==limit→total仍-1、truncated true；offset=10 limit=2 returned0→total-1、truncated true（既有断言保持）。
- `CLFUiProjector` read_file 成功标题：已有范围/返回行数/size 之后，若 `m_readTruncated` 则（当 `m_readTotalLineCount > m_readReturnedLineCount`）追加 ` · 共 N 行`，再追加 ` · 已截断`。完整读取/未知省略规则不变，不显示正文。
- 结果行格式仍三层卡：`⚙ read_file path` → 绿色 `✓ read_file ... · 共 10 行 · 已截断`。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **21 tests / 360 asserts PASS**（350→+10）：offset-only total=offset+returned、limit>returned total已知未截断；既有 limit边界/越界保持未知不造 |
| `qa_CLFUiProjector` | **19 tests / 555 asserts PASS**（553→+2）：truncated 无total→`...已截断`；total5>returned4→`...共 5 行 · 已截断`；完整读取/既有大小格式不变 |
| `qa_CLFViewRenderer` | 22 tests / 507 asserts PASS（未改） |
| `qa_CLFViewStore` | 13 tests / 251 asserts PASS（未改） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，30.80s**，exit 0；`CLFCode.exe --version` v0.13.1 |

## 真实 color-on smoke57（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-read-trunc-smoke-20261225/` README + 1 PNG。
- 自建 WT 新窗口、仅该进程 Remove NO_COLOR、local deepseek-flash 默认配置。scratch `ui-read-smoke.txt` 10行 READ-LINE-01..10 /130B；单行真实 prompt 让模型只调用一次 `read_file`，`path=ui-read-smoke.txt`、`offset=1`，不传 limit。模型真实调用成功、回复 READ_TRUNC_SMOKE_DONE。
- 屏幕实际：`⚙ read_file ui-read-smoke.txt` → `✓ read_file ui-read-smoke.txt:2-10 · 9 行 · 130 B · 共 10 行 · 已截断`。范围用实际返回2-10；共10行来自可确定总数；未在compact输出正文。
- `/exit` 正常返回 PowerShell；自建窗口关闭；进程0；scratch 已删。

## 边界 / 未完成

- 真机仅 offset=1无limit的10行文件；limit-only returned==limit 总数未知、空文件、越界、50MB大文件仅旧/自动测试覆盖。
- 小范围事实/摘要补全，不是阶段 PASS；全局60/多文件、plain、详情分区/复制/锚定、typed warnings/safeInput 等仍缺。整体目标 active。
