# UI 界面信息显示优化 — Round112 稳定性复验：连续两次全量各出现不同非UI间歇失败，第三次全绿

- **日期**：2026-12-16；Round112/120；v0.13.1；仅验证/文档，无代码或测试修改。
- **状态**：HEAD `68d2ff4`（文档），最后生产代码 `f54ea35`，master==origin，worktree clean。整体目标未完成保持active，不标complete/阶段PASS。

## 本轮真实执行记录（按时间，不省略）
1. 第一次全量 `ctest --test-dir build -C Debug --output-on-failure -j6`：**83/84通过，1 failed，exit8，11.75s**。唯一失败 `qa_CLFAsyncTaskManager` (#35) 的 `AB-10 setCancelHandler：已取消立即锁外调用一次；重复取消不重复`，`src/test/qa_CLFAsyncTaskManager.cpp:391` 条件 `activeInCallback.load() == 1` 失败；该进程19 tests/339 asserts，338 passed/1 failed。其余83 targets含最新UI全部通过。`%TEMP%/clf_ui_round112_ctest.log`。属于历史已记录过的AB-10类型间歇（取消回调中重入activeCount的时序断言）。
2. 立即隔离 `qa_CLFAsyncTaskManager.exe` **连续5次**：**5/5 PASS**（每次19 tests/339 asserts）。未改代码或测试。
3. 第二次全量 `ctest … -j6`：**83/84通过，1 failed，exit8，11.68s**。这次AB-10通过，唯一失败变为 `qa_CLFCuaWin32Process` (#25)：`src/test/qa_CLFCuaWin32Process.cpp:507` 系统光标前后坐标相等断言失败（23 tests/293 asserts，292passed/1failed）。`%TEMP%/clf_ui_round112_ctest_rerun.log`。与Round96同一非UI桌面光标敏感项。
4. 静置3秒后隔离 `qa_CLFCuaWin32Process.exe`：**exit0 PASS，23 tests/293 asserts**。`%TEMP%/qa_cuawin32process_round112_afterwait.txt`。
5. 再静置2秒后第三次全量 `ctest … -j6`：**84/84 passed，11.66s，exit0**；CUAProcess #25 Passed6.81s。`%TEMP%/clf_ui_round112_ctest_rerun2.log`。

## 口径与判断（不过度归因）
- 本轮**不是首次全绿**：连续两次全量各出现一个不同非UI间歇失败，第三次全量通过；两个失败项隔离/复跑均通过。事实应完整报告，不能只报告最后一次84/84。
- 无法从本轮证明失败根因；AB-10指向并发取消时序/负载敏感，CUAProcess:507指向全局光标副作用/外部输入敏感。未改无关实现/测试、未删断言、未加重试包装；仅如实记录。
- 这些均不直接涉及本轮八批UI改动（最新生产Renderer/Projector/ToolExecutor/CLFViewTypes）；所有UI targets在三次全量里都通过。但不能因此宣称产品全量测试已稳定或首次全绿无瑕。
- 到目前为止已观察三类非UI间歇：BackgroundShell BP-06（Round91一次）、CUA Win32Process:507（Round96、Round112）、AsyncTaskManager AB-10（Round112；历史也有）。应单独作为测试稳定性/潜在竞态治理任务继续调查；本次UI重点交付不作为其已解决。
- Round112第三次全量通过是当前最新完整成功记录（84/84，11.66s）；历史成功/失败均保留在各自报告。

## 交接与剩余
- 八批主显示成果与最新报告见 `…-助手Markdown轻量降噪.md`、`…-只读工具详情降噪与输入范围.md`、`…-主显示区丰富度与降噪六批更新.md`；证据 `rich-*` 40目录/80PNG。
- 整体目标未完成：完整DiffCard>24折叠/hunk导航/锚定、其他工具深入结构化、完整Markdown富文本、V1/V2剩余边界、正式90项/golden/人工UI-M仍未完成。不标complete/blocked/阶段PASS。
