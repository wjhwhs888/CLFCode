# UI 界面信息显示优化 — Round96 再次间歇观察：qa_CLFCuaWin32Process 外部光标恢复断言

- **日期**：2026-12-16；Round96/120；v0.13.1；仅自动验证/文档，无代码或测试改动。
- **起始状态**：HEAD `f54ea35`，master==origin，worktree clean。Goal继续active（用户延长max120，当前重点主显示区内容丰富度与降噪）。整体未完成，不标complete/阶段PASS。

## 观察记录（不抹去）
1. Round96 新鲜全量 `ctest --test-dir build -C Debug --output-on-failure -j6`：**83/84通过，1 failed，exit8，11.98s**。唯一失败为非本轮UI改动的 `qa_CLFCuaWin32Process`（#25）。其单个测试 `真实父Client→helper type_text→独立泵窗口 WM_CHAR：中文/ASCII逐码元实际到达` 流程在 `src/test/qa_CLFCuaWin32Process.cpp:507` 的 `cursorAfter.x == cursorBefore.x && cursorAfter.y == cursorBefore.y` 断言失败；进程23 tests/293 asserts中292 passed1failed。其余83 targets（含所有最新UI tests）通过。`%TEMP%/clf_ui_round96_ctest.log`。
2. 首次立即隔离重跑 `qa_CLFCuaWin32Process.exe`：仍exit-1，同一line507失败（23/293，292 passed）。说明并非仅并行负载下出现，桌面外部光标瞬态持续了片刻。
3. 等待2s后隔离重试：**连续3次均exit0 PASS**（每次23 tests/293 asserts）。
4. 再次全量 `ctest … -j6`：**84/84 passed，11.78s，exit0**，`qa_CLFCuaWin32Process #25 Passed 6.87 sec`。`%TEMP%/clf_ui_round96_ctest_rerun.log`。
5. 性质口径：这是该Win32 CUA鼠标点击测试对“前后系统光标完全不变”的敏感性；本轮没调用CUA工具/没移动鼠标，也没改该实现/测试。项目历史记录（Round44等）亦有同类外部光标瞬态，隔离/复跑通过。根因只在断言层定位为桌面光标坐标发生改变；究竟外部用户输入/其他桌面程序/测试自身光标恢复时序哪一方导致未进一步归因，保留为间歇观察，不写成产品缺陷已修复，也不写成首次全绿无瑕。未改测试阈值/未删断言/未重试包装。

## 当前有效验证与状态
- 同代码（HEAD f54ea35）在Round93、Round92/91复跑、Round96复跑均有完整84/84全绿记录；Round91曾一次qa_CLFBackgroundShell BP-06间歇失败，Round96出现的是另一个非UI `qa_CLFCuaWin32Process` line507；两者均保留、后续通过，均未证明为UI新回归。
- 证据/交接不因本轮改变：八批主显示成果见各报告；`rich-*`最新40目录/80PNG。
- 正式90项/golden/人工UI-M与V1/V2剩余边界仍未完成；整体目标未完成，goal保持active不标complete/阶段PASS。

## 后续建议
- 如继续把自动化稳定性纳入收口，单独调查/稳定化两个非UI间歇测试（BackgroundShell落盘→wake可见性竞态、CUA Win32 cursor全局副作用测试隔离/授时/断言范围），须另按测试治理门禁，不在UI功能批次偷改无关断言。
