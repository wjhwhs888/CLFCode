# 截断 diff 标题明示「已截断」真实 color-on smoke56（2026-12-25）

- **基线**：`3dbbec4`（v0.13.1，截断 diff retained 详情已入）；本轮代码 `e898eb7`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，25.29s** exit0。
- **启动**：CUA `term.launch()` 新建自建 WT 窗口；仅该进程移除 NO_COLOR；local deepseek-flash 默认配置；未触碰原隐藏窗口/用户截图。
- **真实数据**：单行 prompt 让模型仅用一次 `write_file` 新建 `ui-trunc-smoke.txt` 为 `TRUNC-001..210` 210 行。模型真实调用成功并回复 `TRUNC_SMOKE_DONE`；PowerShell 读回210行。

## 真机观察

1. `default-title-已截断.png`：默认 compact 实际显示
   - `⚙ write_file ui-trunc-smoke.txt`
   - `✓ 新建 ui-trunc-smoke.txt · 已截断`
   
   不再只是无解释地省略计数；无 `+N -M`/hunk 精确数字、无折叠铺开。
2. `ctrl-o-retained-detail-still-full.png`：Ctrl+O 首屏仍见 `181 + TRUNC-181`…`200 + TRUNC-200` + `… 详情已截断（后端/显示上限）`（完整 retained 详情未回退旧32行）。
3. `/exit` 正常回 PowerShell；关闭自建窗口；进程0；`ui-trunc-smoke.txt` 已删。

## 自动验证

- `qa_CLFToolExecutor` **21 tests / 350 asserts PASS**（343→+7）：新增真实 write_file 3001行→CLFDiff提前 truncated（diffLines空），但 m_diffTruncated=true、m_diffLines/m_diffFullLines 非空且含 `3000` 原因摘要行。
- `qa_CLFUiProjector` **19 tests / 553 asserts PASS**（548→+5）：截断 full 块标题含` · 已截断`；0行截断也标题`✓ write_file big.txt · 已截断`、`m_detailTruncated=true`/reason后端截断。
- `qa_CLFViewRenderer` **22 tests / 507 asserts PASS**（506→+1）：截断 compact 含已截断且无row内容。
- `qa_CLFViewStore` 13/251 PASS；全量ctest **85/85 passed，25.29s**；`--version` v0.13.1。

## 边界

- 真机仅210行 retained 截断（rendered lines exceeded 200）的标题「已截断」与详情未回退；>3000源行/>500KB 早期截断（保留原因行）只由自动测试/后端真实调用覆盖，未真机（需要模型输出超大文件不现实）。
- 非阶段 PASS，整体目标 active。
