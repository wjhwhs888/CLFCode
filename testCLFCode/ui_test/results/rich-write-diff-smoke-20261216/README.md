# 真实 write_file rich diff 开发者 CUA 冒烟证据（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug，`bin/Debug/CLFCode.exe`，基线 `2eb116f` + 本轮无代码改动（写 diff 第一阶段）；`--version` v0.13.1。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke5 diff`；pwsh 启动；本会话 `NO_COLOR` 非空 → `render_mode=rich color=off`，ASCII `[OK]` fallback。
- **操作**：CUA 窗口级键入（local `deepseek-flash`）：`请调用 write_file 工具创建文件 testCLFCode/ui_test/tmp/rich-diff-smoke/new.txt，内容第一行 alpha，第二行 beta。不要调用其他工具，完成后只回复 done。`
- **实际效果**：模型调用 `write_file` 成功创建 scratch 文件（内容字节 `alpha\nbeta\n`，2 行）；随后手动 `Ctrl+O` 切 detailed，再 `/exit` 退出、关闭窗口，删除 scratch 目录 `testCLFCode/ui_test/tmp`（未提交）。
- **截图**：
  - `write-diff-compact.png`：rich compact 工具卡一行 `[OK] write_file testCLFCode/ui_test/tmp/rich-diff-smoke/new.txt · +3 -0 · 1 hunk`，最终回答 `done`。
  - `write-diff-ctrl-o-detailed.png`：Ctrl+O detailed 在同 store 内展开后端 diff 预览文本：
    ```
    [OK] write_file testCLFCode/ui_test/tmp/rich-diff-smoke/new.txt · +3 -0 · 1 hunk
      ⎿ +3 -0 in 1 hunk
      @@ -1 +1 @@
       1 + alpha
       2 + beta
       3 +
    done
    ```
    无 raw JSON summary；预览文本行按 Muted 显示（截图中近白）。

## 观察到的事实/缺陷（未在本轮修）

- **后端预览计数与实际文件行数不一致（既有 diff 预览语义）**：实际新建文件内容为两行 `alpha`、`beta`（末尾 `\n`），工具卡/旧 preview 统计却报 `+3 -0`。展开预览显示 `3 +` 为尾部空行，表明既有 diff 预览把末尾换行当作额外汇增空行计数；本批只是消费该预览统计，由此在 rich 标题如实透出该旧偏差。自动 Projector 用例用合成计数（+2 -1）只证明投影规则，**不证明后端计数对尾部换行的准确性**。后续需追溯 diff 统计/行切分的根因（修根后同步回归 legacy `displayResult` 与相关 diff 测试）。
- Ctrl+O detailed 只是把旧预览行文本整体以 Muted 展示，不是设计最终 DiffCard（无阈值折叠/增删着色/专门复制）；`@@ -1 +1 @@` 为旧预览格式（新文件也显示旧侧范围）。
