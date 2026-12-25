# 非命令工具结果行显示实测耗时真实 color-on smoke61（2026-12-25）

- **基线**：`b8753d2`（v0.13.1）；本轮代码 `1c8dc65`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，20.88s** exit0。
- **启动**：CUA `term.launch()` 自建 WT 窗口；仅该进程移除 NO_COLOR；local deepseek-flash 默认配置。
- **真实数据**：单行 prompt 要求模型只调用一次 `read_file` 读项目根 `VERSION`，回复 `DURATION_OK`。模型真实调用成功。
- `read-file-result-includes-actual-duration.png`：默认 compact 实际：
  ```
  ⚙ read_file VERSION
  ✓ read_file VERSION:1-1 · 1 行 · 9 B · 6ms
  DURATION_OK
  ```
  结果行在范围/行数/大小后追加后端实测 handler 耗时 `6ms`（绿色 Success tone）；`--version` 未变。
- `/exit` 正常回 PowerShell；关闭自建窗口；CLFCode 进程0；无 scratch 文件。

## 自动验证

- `qa_CLFUiProjector` 20 tests / 563 asserts PASS：12处既有标题断言更新为带实际时长：read_file 12ms、write_file 8ms、web_fetch 42ms；覆盖已截断/共N行/size/空文件/旧无字段/新建/更新（仍有对应断言）。全量其他套件仍过。
- `qa_CLFViewRenderer` 22 tests / 507 asserts PASS：read_file 标题 `... · 5ms`、失败工具 `✗ some_tool target · 5ms` 统一后缀；两个断言更新。
- `qa_CLFToolExecutor`23/386、`qa_CLFViewStore`13/251、`qa_CLFViewTerminalAdapter` 通过；全量85/85 passed 20.88s；`--version` v0.13.1。

## 边界

- 真机仅 color-on read_file VERSION 成功场景；其它工具 duration 与失败/取消/毫秒格式由自动断言/既有函数测试覆盖（duration -1 不造）。
- 仅非命令工具标题追加实际耗时；execute_command 原有序不变；未改后端耗时采集。全局60多文件/plain/详情复制锚定仍缺，非阶段 PASS，整体 active。
