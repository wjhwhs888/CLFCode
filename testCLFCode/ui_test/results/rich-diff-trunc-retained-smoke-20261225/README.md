# 截断 diff 的 Ctrl+O 完整 retained 详情真实 color-on smoke55（2026-12-25）

- **基线**：`dd00564`（v0.13.1，含 CLFDiff 200行边界修复）；本轮代码 `c4f9063`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，13.84s** exit0。
- **启动**：CUA `term.launch()` 新建自建 Windows Terminal 窗口；仅该进程移除 `NO_COLOR`；默认 local `deepseek-flash`、无临时配置；未触碰原有隐藏窗口/用户截图。
- **真实数据**：同一单行 prompt 要求模型只调用一次 `write_file` 新建 `ui-trunc-smoke.txt` 为 `TRUNC-001`..`TRUNC-210` 共210行。模型真实调用成功、回复 `TRUNC_SMOKE_DONE`；PowerShell 读回 210 行 / 2100 字节（首 TRUNC-001，尾 TRUNC-210）。CLFDiff 仍只 retained 前200个渲染行（`truncated=true`）。

## 真机观察

1. `default-truncated-no-counts.png`：默认 compact 仍 `⚙ write_file ui-trunc-smoke.txt` → `✓ 新建 ui-trunc-smoke.txt`，**无 +N -M/hunk 精确计数**（与 smoke54 相同，未把截断当完整）。
2. `ctrl-o-retained-detail-first-view.png`：按 Ctrl+O 后首屏（自动在底部）实际见 `181 + TRUNC-181` … `199 + TRUNC-199`、`200 + TRUNC-200`、`… 详情已截断（后端/显示上限）`。不再是旧版 `… 其余 169 行` 后只剩185..200；第181..184 现在也真实出现。
3. `ctrl-o-retained-top-with-reason.png`：滚动到顶实际见 `✓ 新建 ui-trunc-smoke.txt`、`⎿ rendered lines exceeded 200`、`@@ -1 +1 @@`、`1 + TRUNC-001` … `20 + TRUNC-020`。
4. `ctrl-o-retained-full-top.png` / `ctrl-o-retained-top.png` / `ctrl-o-retained-bottom-after-change.png`：滚动经过 `TRUNC-091..113` 等中段并回到 200 尾部；滚动累计的终端可访问文本中 `TRUNC-001..TRUNC-200` **全部出现，missing=0**；旧 `其余 169 行` 标记不再出现；`TRUNC-201` 未出现（210 行磁盘文件但 diff retained 至200行），不伪造显示未保留行。
5. `/exit` 正常返回 PowerShell，关闭自建窗口；CLFCode 进程 0；`ui-trunc-smoke.txt` 已删。

## 自动验证

- `qa_CLFToolExecutor` **21 tests / 343 asserts PASS**（335→+8）：真实 write_file 210行→`m_diffTruncated`，`m_diffFullLines` 保留≥200行且比旧32行 `m_diffLines` 长、样式对齐、含 TRUNC-200。
- `qa_CLFUiProjector` **19 tests / 548 asserts PASS**（538→+10）：截断但full样式对齐 → compact两flag均false、`m_detailTruncated=true`/原因`后端截断`、`m_detailLines=25(合成)`/copyText含full-24；样式不齐仍回退旧5条预览。
- `qa_CLFViewRenderer` **22 tests / 506 asserts PASS**（498→+8）：截断详细/verbose 含 row-00 与 row-24、无折叠提示、有`详情已截断`；compact无row文字。
- `qa_CLFViewStore` 13/251 PASS；全量ctest **85/85 passed，13.84s**；`--version` v0.13.1。

## 边界

- 真机只证 color-on、单文件新建、210行→CLFDiff retained200 时的 Ctrl+O 读数；其它截断原因（3000源行/500KB）未新真机。
- 详情现在用 `buildDiffLines(preview,0)` 的完整 retained 预览（`m_diffFullLines`）；上限仍是 CLFDiff 200渲染行/3000源行/500KB，不等于未截断原文；Store 256KiB/块、8MiB/store 预算仍适用。整目标未完成，非阶段 PASS。
