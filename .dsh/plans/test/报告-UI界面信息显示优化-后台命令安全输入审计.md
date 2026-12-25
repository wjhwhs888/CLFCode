# UI 界面信息显示优化 — run_command_background 安全输入审计

- **日期**：2026-12-25；基线 `45296f0`（v0.13.1）；本轮代码 `ee8f57b`。
- **依据**：已批准设计 v1.2 §13.1/§13.7（普通工具 Ctrl+O/verbose 可显示安全 input；总长2KiB UTF8安全截断）。前几批已覆盖 execute_command/search/read/list/web/echo，本轮补 `run_command_background` 的 command/cwd；仍不包含 CUA、secret 或其它敏感原文。
- **范围**：`CLFCore/CLFToolExecutor.cpp buildSafeInvocationInput` + 测试。只影响 rich Projector 可消费的 InvocationMeta.m_safeInput（ToolStarted/ToolFinished 都带），不改后台运行/通知/模型可见 JSON/预算。

## 实现

- `buildSafeInvocationInput` 新增 `run_command_background` 分支：`command` string 原样作为安全输入（可多行）；若存在非空 `cwd` string 且 command 非空，追加 `\ncwd: <cwd>`；只有 cwd 没 command 时也显示 `cwd: ...`（text 初始空时不会多加前导换行）。沿用函数尾部总长上限2048 UTF-8安全头截断（标记`输入过长已截断`）与非法参数返回空。
- Projector 既有通用逻辑会把 m_safeInput 放 `m_inputText`：默认 compact 不显示；Ctrl+O/verbose 才显示 `输入:` 多行 Muted 对齐。后台工具结果标题/详情逻辑不变。
- 本轮未处理 `run_command_background` 详情中 handler 结果 summary JSON；它仍是旧回退（真机截图可见）。这是显式保留的剩余缺口，不冒充美化完成。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **22 tests / 376 asserts PASS**（372→+4）：多行 command+cwd → `npm run dev\n--watch\ncwd: web`；仅 command → 原样；6000字符 command → 含`输入过长已截断`且截短 |
| 其它相关 | qa_CLFUiProjector 19/555、qa_CLFViewRenderer 22/507、qa_CLFViewStore 13/251 PASS（未改） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，13.61s**，exit 0；`--version` v0.13.1 |

## 真实 color-on smoke59（开发者 CUA，非正式）

- 证据 `testCLFCode/ui_test/results/rich-bg-safeinput-smoke-20261225/` README + 2 PNG。
- 自建新 WT 窗口、仅该进程移除 NO_COLOR、local deepseek-flash 默认配置。真实 prompt 让模型只调用一次 `run_command_background`：command `cmd /c echo BG_AUDIT_OK`、cwd `src`。模型真实调用，后台任务 job-ba179f0b 立即启动并快速完成；完成自动唤醒父模型，屏幕出现两次 BG_SMOKE_DONE（真实两回合，不是输入重复）。
- 默认 compact 实际仅 `⚙ run_command_background cmd /c echo BG_AUDIT_OK` → 绿色 `✓ run_command_background …`，不显示完整输入。
- Ctrl+O 实际 Muted 显示 `输入: cmd /c echo BG_AUDIT_OK` 与对齐的 `cwd: src`（完整 command+cwd）；随后仍可见旧 handler summary JSON（本轮未改该输出的回退，注明剩余）。
- `/exit` 正常返回 PowerShell；自建窗口关闭；CLFCode 进程0；无新增 scratch 文件。

## 边界 / 未完成

- 真机仅 color-on、单次后台命令、command+cwd、快速完成+自动唤醒；NO_COLOR/窄窗/无cwd/多行/超长只由自动测试。
- 只补 `run_command_background` safeInput，其它工具输入/输出未拓展；后台结果详情 JSON 未美化；全局60/多文件、plain、详情复制/锚定等仍缺。整体目标 active，不标阶段 PASS。
