# run_command_background 安全输入审计真实 color-on smoke59（2026-12-25）

- **基线**：`45296f0`（v0.13.1，typed warnings 已入）；本轮代码 `ee8f57b`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，13.61s** exit0。
- **启动**：CUA `term.launch()` 自建 Windows Terminal 新窗口；仅该进程移除 NO_COLOR；local deepseek-flash 默认配置；未触碰原隐藏窗口/用户截图。
- **真实数据**：单行 prompt「只调用一次 run_command_background：command 原样为 `cmd /c echo BG_AUDIT_OK`，cwd 为 `src`，不要调用其它工具，完成后只回复 BG_SMOKE_DONE」。模型真实调用一次；工具立即返回 taskId `job-ba179f0b`，后台命令快速完成并自动唤醒父模型（因此屏幕上出现两次 BG_SMOKE_DONE 属真实两回合，不是输入重复）。
- `default-background-command-title.png`：默认 compact 只显示 `⚙ run_command_background cmd /c echo BG_AUDIT_OK` 与绿色 `✓ run_command_background cmd /c echo BG_AUDIT_OK`，**不显示完整输入**。
- `ctrl-o-safe-input-full-command-and-cwd.png`：按 Ctrl+O 后，真实出现 Muted 安全输入段
  ```
    输入: cmd /c echo BG_AUDIT_OK
          cwd: src
  ```
  即完整 command + 可选 cwd（2 行对齐）；这是本轮新增的 m_safeInput。详情随后仍显示旧的结果 summary JSON `{"content":"started background command job-ba179f0b ...","success":true,"taskId":"job-ba179f0b"}` —— 本轮未美化 run_command_background 的详情输出，属剩余缺口。
- `/exit` 正常回 PowerShell；关闭自建窗口；CLFCode 进程0；无新增 scratch。

## 自动验证

- `qa_CLFToolExecutor` **22 tests / 376 asserts PASS**（22/372 → +4）：run_command_background 多行 command+cwd → `npm run dev\n--watch\ncwd: web`；仅 command → 原样；6000 字符超长命令→含`输入过长已截断`且 <6000，2KiB 上限沿用。
- qa_CLFUiProjector 19/555、qa_CLFViewRenderer 22/507、qa_CLFViewStore 13/251 PASS（未改）；全量85/85 13.61s；`--version` v0.13.1。

## 边界

- 真机仅 color-on 单次 run_command_background、command+cwd、快速完成（含自动唤醒）；NO_COLOR/窄窗/无cwd/超长/多行仅自动；结果JSON详情仍未美化。
- 仅新增后台命令 safeInput 审计，不改后台管理器/通知/运行语义；非阶段 PASS，整体 active。
