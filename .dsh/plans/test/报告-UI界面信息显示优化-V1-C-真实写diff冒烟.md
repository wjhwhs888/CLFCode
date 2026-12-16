# UI 界面信息显示优化 — V1-C 真实写 diff 开发者 CUA 冒烟与计数偏差记录

- **日期**：2026-12-16
- **基线**：v0.13.1；提交 `2eb116f`（写 diff 事实/摘要第一阶段）
- **性质**：开发者端到端冒烟证据；**不替代正式 UI-M 人工签认/自动化 oracle**。
- **结论**：真实 local `deepseek-flash` → `write_file` → rich 控制器标题与 Ctrl+O detailed 预览文本**可见生效**；同时暴露**既有后端 diff 预览统计把末尾换行计成额外 `+` 空行**（2 行文件报 `+3 -0`）的偏差，本轮未修，不宣称计数准确/完整 DiffCard PASS。

## 一、实际执行

- Windows Terminal 新窗口 `CLFCode UI smoke5 diff`，pwsh 启动 `bin\Debug\CLFCode.exe`；本会话 NO_COLOR 非空 → `render_mode=rich color=off`（ASCII `[OK]`）。
- CUA 键入：`请调用 write_file 工具创建文件 testCLFCode/ui_test/tmp/rich-diff-smoke/new.txt，内容第一行 alpha，第二行 beta。不要调用其他工具，完成后只回复 done。`
- 模型真实调用 `write_file` 成功；scratch 文件实际字节 `alpha\nbeta\n`（2 行）。随后按 **Ctrl+O** 进 detailed，再 `/exit` 正常退出、关闭窗口，删除 scratch 临时目录（不提交）。
- 证据目录：`testCLFCode/ui_test/results/rich-write-diff-smoke-20261216/`：
  - `write-diff-compact.png`：工具卡 `[OK] write_file …new.txt · +3 -0 · 1 hunk`，最终回答 `done`。
  - `write-diff-ctrl-o-detailed.png`：detailed 展开：
    ```
    [OK] write_file …new.txt · +3 -0 · 1 hunk
      ⎿ +3 -0 in 1 hunk
      @@ -1 +1 @@
       1 + alpha
       2 + beta
       3 +
    done
    ```

## 二、验证了什么

- 后端 `ToolExecutor.finalize` 在真实成功 write_file 后确实填充了 diff 计数/truncated/预览文本事实，Projector 将其显示在 rich 工具卡（无 raw JSON），即上一批合成 Projector 断言之外的真实链路成立。
- Ctrl+O detailed 能展开 diff 预览文本（替代 raw JSON summary）；再次退出后 `/exit` 正常。
- compact 仅显示摘要标题，未打印整段 diff。

## 三、暴露偏差（未修，不宣称准确）

- **`+3 -0` vs 实际 2 行**：模型写入内容为 `alpha\nbeta\n`；旧 diff 预览统计及预览行把尾部换行产生的空行算作 `3 +`。这是既有 preview/diff 统计语义，本批未改算法，只是消费并在 rich 标题如实透出。它可能导致用户看到新增行数多 1；应作为缺陷后续追溯（行切分/末尾换行处理），修根时同步核对 legacy `displayResult` 和既有 diff 测试期望。
- 自动 `qa_CLFUiProjector` 的 +2 -1 是合成统计验证显示规则，不覆盖后端统计边界；本冒烟不把 diff 计数准确性写成 PASS。
- detailed 仍是旧预览文本 Muted 整体展示（`⎿`/`@@ -1 +1 @@`/编号行），不是设计最终完整 DiffCard：无 24/12/6/60 阈值折叠、无 added 绿/removed 红着色、无专用复制去装饰、无按键逐 hunk 展开；新文件 `@@ -1 +1 @@` 也仍是旧预览格式。
- 仅 1 条真实写操作冒烟、NO_COLOR 无色路径；未测 edit_file/修改已有文件/删除/二进制/大 diff 截断显示；无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 四、后续

先修后端 diff 预览尾部换行计数根因并回归；再做完整 DiffCard（阈值/折叠/增删着色/专用复制）及更多真实写操作边界冒烟。
