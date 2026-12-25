# UI 界面信息显示优化 — 非命令工具结果行显示后端实测耗时

- **日期**：2026-12-25；基线 `b8753d2`（v0.13.1）；本轮代码 `1c8dc65`。
- **依据**：已批准设计 v1.2 §13.1 `m_durationMs` 是实际 handler 执行（单调毫秒；-1 未知不造）。此前仅 execute_command 在结果行显示耗时；read_file/search/list/web/write 等仍忽略该事实。本轮统一在结果行末尾显示非命令工具实际耗时，作为「主显示区内容丰富度」收尾补充；不新增采集/不改后端。
- **范围**：`CLFView/CLFUiProjector.cpp` 结果行组装 + 既有测试期望更新。未改 Renderer/后端。

## 实现

- 在 `onToolFinished` structured outcome 块末尾：`if (name != "execute_command" && meta.m_durationMs >= 0) b.m_title += " · " + formatToolDuration(meta.m_durationMs);`
  - 与 execute_command 已有耗时（退出码后、行数前）不重复。
  - 对成功/失败/取消等所有有 `ev.m_toolOutcome` 的工具统一追加；`m_durationMs=-1` 未知/fallback 不显示。耗时文本沿用既有 `formatToolDuration`（<1s ms、<60s 一位小数秒、>=60s NmNs）。
  - 不影响 compact 摘要预算行、详情、warning/输入、diff 折叠、标题状态 tone。
- 实际可见例：`✓ read_file VERSION:1-1 · 1 行 · 9 B · 6ms`；`✓ write_file src/a.cpp · +2 -1 · 1 hunk · 8ms`；`✓ web_fetch … · HTTP 200 · 1.2 KB · 42ms`。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFUiProjector` | **20 tests / 563 asserts PASS**（更新12处既有title断言带实际耗时：read 12ms/write8ms/web42ms；范围/截断/共N行/empty/old无字段/新建/update等覆盖保留） |
| `qa_CLFViewRenderer` | **22 tests / 507 asserts PASS**（更新2处：read 5ms、失败 some_tool `✗ … · 5ms`） |
| 其它相关 | `qa_CLFToolExecutor`23/386、`qa_CLFViewStore`13/251、`qa_CLFViewTerminalAdapter` PASS；全量 **85/85 passed，20.88s** exit0；`--version` v0.13.1 |
| 未知/负耗时 | 既有 `-1 不造耗时` 用例继续通过（execute_command 及通用 guard） |

## 真实 color-on smoke61（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-tool-duration-smoke-20261225/` README+1PNG。
- 自建 WT 新窗口、仅该进程移除 NO_COLOR、local deepseek-flash 默认配置。单行 prompt 要求只调一次 read_file 读项目根 VERSION；模型真实调用成功并回复 DURATION_OK。
- 默认 compact 实际显示 `⚙ read_file VERSION` → 绿 `✓ read_file VERSION:1-1 · 1 行 · 9 B · 6ms` → DURATION_OK。实际处理耗时6ms由后端测得，所有层仍三层样式。
- `/exit` 正常回 PowerShell；自建窗口关闭；进程0；无 scratch。

## 边界 / 未完成

- 真机仅 color-on read_file 成功场景；其它工具耗时与失败/取消/秒级格式仅自动测试覆盖。
- 只展示耗时，不改采集/不影响模型；全局60/多文件、plain、详情分区/复制/锚定等仍缺；整体 active，不标阶段 PASS。
