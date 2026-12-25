# 大 diff 紧凑折叠真实 color-on smoke52（2026-12-25）

- **基线**：`1901832`（v0.13.1）；本轮代码 `861e390`；状态同步 `bf2f6bd`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，20.29s** exit0。
- **启动**：CUA `term.launch()` 新建自建 Windows PowerShell 窗口，仅在该进程 `Remove-Item Env:NO_COLOR`，`.\bin\Debug\CLFCode.exe` 默认 local `deepseek-flash`、无临时配置；未触碰用户已有窗口。
- **真实数据**：scratch `ui-big-diff-smoke.txt` 原为 3 行 `HEADER-KEEP-1/2/3`。单行真实用户请求要求只调用一次 `write_file` 重写：前 3 行保持原样，之后依次 `BIG-DIFF-01`…`BIG-DIFF-25` 共 25 行，完成后只回复 `BIG_DIFF_DONE`。模型真实调用一次 `write_file`；读回 28 行、`BIG_DIFF_DONE` 正常显示。

## 真机观察

1. **默认 compact 折叠** `default-fold-first12-hint7-last6.png`：三层卡实际显示
   ```
   ⚙ write_file ui-big-diff-smoke.txt
   ✓ write_file ui-big-diff-smoke.txt · +25 -0 · 1 hunk
         4 + BIG-DIFF-01
         ...
        15 + BIG-DIFF-12
     … 折叠 7 行改动 · Ctrl+O 查看详情
        23 + BIG-DIFF-20
         ...
        28 + BIG-DIFF-25
   ```
   即完整未裁剪预览事实 C=25：只显示前 12 个 Added 改动行（行号 4..15）、F=C−18=7 的 Muted 折叠提示、末 6 个 Added 行（行号 23..28）；BIG-DIFF-13..19 / 行号16..22 未显示；加行仍为 Added 绿色，原数字行号/行文本原样；灰色审计摘要不在 compact 重复。
2. **Ctrl+O 详细** `ctrl-o-full-numbered-diff-top.png` / `ctrl-o-full-numbered-diff.png` / `ctrl-o-full-numbered-diff-bottom.png`：实际出现灰色审计摘要 `⎿ +25 -0 in 1 hunk`、`@@ -1 +1 @@`、原行号 context 1..3（HEADER-KEEP-1..3）与全部 Added 行 BIG-DIFF-01..25（行号4..28）；逐次滚动读到的文本合集中 25 个标记全部出现，无 `折叠` 提示；不再只显示旧的 32 行裁剪预览。
3. **再次 Ctrl+O** `ctrl-o-toggle-back-to-folded.png`：恢复 compact 折叠视图；与默认截图字节相同（SHA-256 前缀 `C47E86BA014BCBA2`）。
4. `/exit` 正常保存并返回 PowerShell；关闭自建窗口后 `CLFCode` 进程数 0，scratch 已删，未提交用户提供的两张未跟踪截图。

## 边界

- 真机仅单文件、单一 hunk、纯新增 C=25、color-on。C=24 边界 / 混合 Added+Removed / 缺一行的不完整完整预览 / 样式未对齐 / 截断回退由自动测试覆盖；多文件全局 60 预算（UI-DIF-03）、删除/binary、跨 hunk 真机、其它宽度/NO_COLOR 未覆盖。
- 仍是分阶段实现，不是完整 DiffCard、正式 UI-M/golden/90 项或阶段 PASS；整体目标未完成。
