# diff 截断边界真实 color-on smoke54（2026-12-25）

- **基线**：`e510c9d`（v0.13.1，写操作 create/update 已入）；本轮代码修复 `CLFDiff` 的 200 渲染行误标截断边界（无 UI 文案/布局改动）。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，17.38s** exit0。
- **启动**：CUA 新建自建 Windows Terminal 窗口；仅该进程 `Remove-Item Env:NO_COLOR`；默认 local deepseek-flash 无临时配置。首次粘贴启动命令时输入前导被终端吞掉致起命令未执行，观察后重新发送正常启动（未改其它窗口）。
- **真实数据**：默认 rich color-on，单行请求要求只调用一次 `write_file` 新建 `ui-trunc-smoke.txt`，内容 `TRUNC-001`…`TRUNC-210` 共 210 行。模型真实调用 write_file，告示 `TRUNC_SMOKE_DONE`；PowerShell 读回 210 行、2100 字节、首尾正确。

## 真机观察

1. `truncated-create-title-no-counts.png`：默认 compact 实际只显示
   ```
   ⚙ write_file ui-trunc-smoke.txt
   ✓ 新建 ui-trunc-smoke.txt
   ```
   **不显示** `+N -M`/hunk 精确计数（真实 `CLFDiffStats.truncated=true`，`rendered lines exceeded 200`）——不能把截断预览当完整总数；三层动作/新建结果保留。
2. `ctrl-o-truncated-detail-top.png`：Ctrl+O 顶部实际 `✓ 新建 ui-trunc-smoke.txt` 下 `⎿ rendered lines exceeded 200`、`@@ -1 +1 @@`、`1 + TRUNC-001`…；
3. `ctrl-o-truncated-diff-detail.png`：详情下部实际见 `… 其余 169 行`、`185 + TRUNC-185`…`200 + TRUNC-200`、`… 详情已截断（后端/显示上限）`。详情仍是既有 32 行显示裁剪的 preview（head 16 + tail 16）；未把 210 行全部 retained 展示，这是后续完整 DiffCard/详情保留的剩余边界，不是本 smoke 的 PASS 项。
4. `/exit` 正常返回 PowerShell；关闭自建窗口；CLFCode 进程 0；`ui-trunc-smoke.txt` 已删。没有触碰用户原有隐藏窗口或用户两张未跟踪截图。

## 自动边界修复（本轮核心）

- 原 `CLFDiff.cpp computeDiff` 在 `renderedLines==200` 时只看 `k+1<totalRaw` 就标 `truncated` 并加 `... (0 lines omitted)`；当 200 个可渲染行已完整覆盖全部 keepFlag 行、后面仅是不参与渲染的未变更 raw 行时会**误报截断**。
- 修复：渲染到 200 后先统计后续 `keepFlag` 行；`skippedLines==0` 时 `continue` 不标截断；>0 才追加 `... (N lines omitted)`、`stats.truncated=true`。
- `qa_CLFCapabilities` 新增 S6b：恰好 500KB/3000 行不截断、超 1 字节/1 行即截断空结果；中段改95行→恰200可渲染行后接大量未变更行 → `!truncated` 无 `0 lines omitted`；改96行→202可渲染行 → `truncated` 且 `2 lines omitted`。**15 tests / 94 asserts PASS**（14/78 → +1/+16）。
- 全量 ctest 85/85；收尾前 `CLFCode.exe --version` v0.13.1。

## 边界

- 真机只证明 >200 行截断时不显示精确计数并显示原因/截断标记；未证明恰好200行不误标的真机（纯算法自动覆盖），也未做截断详情显示全部200 retained lines（当前只旧32行裁剪 preview）。颜色/窄窗/其它工具未逐一真机。
- 本轮不是阶段 PASS；完整 DiffCard/plain/详情复制锚定等仍缺，整体进行中。
