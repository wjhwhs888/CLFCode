# UI 界面信息显示优化 — execute_command 默认主显示紧凑实测耗时（延长后连续第五批）

- **日期**：2026-12-16；v0.13.1；基线`5eef741`；用户重点：主显示区内容丰富度与降噪。
- **依据**：已批准§3.2 execute_command成功标题示例含退出码/耗时/行数；后端OutcomeMeta已有`m_durationMs`实测handler耗时但从不在主显示输出。本轮只加一个高信号短字段，不增行不刷屏、未知不造，直接让用户判断慢命令/测试耗时。
- **结论**：execute_command标题按`退出 … · 耗时 · 行数/无输出`追加紧凑耗时；truncated long command其余高信号字段仍可见。真机真实Sleep1200ms命令默认标题实际 `退出 0 · 1.4s · 1 行`，短stdout仍内联TIMING_OK。

## 一、生产改动
- `CLFView/CLFUiProjector.cpp`：
  - 新增匿名 `formatToolDuration(int durationMs)`（仅显示）：<0返回空；<1000→`Nms`（避免0.1s精度吞掉短命令/误成0.0s）；<60000→一位小数秒`X.Ys`；>=60000→四舍五入整秒后`Nm`/`NmNs`。
  - execute_command成功：退出码后、stdout行数/无输出前，若`m_durationMs>=0`追加` · <dur>`；例`退出 0 · 1.4s · 1 行`。
  - ProcessExit失败：退出码后同理追加` · <dur>`；其它失败/取消等如后端给实际duration>=0也追加；fallback `m_durationMs=-1`不显示不造。状态由后端outcome/exit code判定，本改动不改变成败。
  - 其它工具标题未改；默认一行标题只增加短字段，不新增行/raw/长日志。
- 无新配置/无后端业务改动。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（新增耗时格式/顺序/未知/失败测试） | **15 tests / 281 asserts PASS**（上批14/265；+1/+16） |
| `qa_CLFUiProjector.exe` | 17/491 asserts PASS（既有命令摘要无回归） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，16.21s** exit0（本次全量耗时较高但全过） |
| `CLFCode.exe --version` | v0.13.1 exit0 |

断言：成功exit0、42ms、1行→实际标题`✓ execute_command echo hello · 退出 0 · 42ms · 1 行`；12345ms/0行→`退出 0 · 12.3s · 无输出`；65000ms→`· 1m5s`；duration=-1未知→不出现耗时/ms单位；失败ProcessExit exit2、1500ms→`✗ execute_command false · 退出 2 · 1.5s`。既有无duration(-1)测试标题保持。

## 三、真实rich CUA smoke43（开发者非正式）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。真实模型只调用一次execute_command运行PowerShell `Start-Sleep -Milliseconds 1200; Write-Output TIMING_OK`，只回复timed。
- 默认主显示实际 `[OK] execute_command powershell -NoProfile -Command "Start-Sleep -Millise... · 退出 0 · 1.4s · 1 行`，下一行短stdout `TIMING_OK`，随后timed。确认新增后端实测耗时1.4s合理且不压掉退出码/行数；长命令仍正常宽度截断。`/exit`正常回PowerShell、窗口F4关、进程0。证据 `testCLFCode/ui_test/results/rich-command-duration-smoke-20261216/`（README+1png）。

## 四、边界
- 真机仅成功exit0/>1s/1行/stdout小；<1s毫秒、分钟级、失败耗时、未知-1、无退出码只自动。未做性能基准/耗时拆分（handler总耗时，不含确认排队）；其它工具耗时未显示。无正式UI-M/golden/90项回填/阶段PASS；整体未完成active。
