# UI 界面信息显示优化 — Round91 主显示七批核验与间歇失败观察（如实记录）

- **日期**：2026-12-16；Round91/120；v0.13.1；用户重点主显示区内容丰富度与降噪。
- **Goal**：active rev10 roundsStarted91/max120 armed；整体未完成，不标complete/阶段PASS。本轮仅核验/文档，无代码或测试修改。

## 一、最终状态
- HEAD `3c3bb4f`（连续第七批只读输入范围审计+search/list明文详情），master==origin/master0/0，worktree clean。
- `rich-*`证据 **39目录/79PNG**（七批新增：display-noise3、quiet-thought2、small-diff-default2、todo-detail2、command-duration1、command-input-audit2、search-detail-readable3含修复前），均开发者CUA/自动，不是人工UI-M。
- CLFCode进程0；temp smoke配置0；v0.13.1。

## 二、Round91全量验证与异常（不掩盖）
1. 第一次 `ctest --test-dir build -C Debug --output-on-failure -j6`（Round91新鲜）：**83/84通过，1 failed，exit8，11.57s**。唯一失败：非本轮UI代码 covered的 `qa_CLFBackgroundShell`（Test #47），`BP-06 落盘先于 work/入队/wake；launch→finish 行内容与顺序`，`src/test/qa_CLFBackgroundShell.cpp:814` 条件 `wakeSawFinish.load()` 为false；该进程tests26/asserts355中354 passed1failed。其余83 targets含所有UI/Renderer/ToolExecutor最新测试通过。日志 `%TEMP%/clf_ui_round91_ctest.log`。
2. 立即隔离重跑 `qa_CLFBackgroundShell.exe`：exit0，**26 tests/355 asserts PASS**。
3. 连续12次隔离重跑：**12/12 PASS，0 failed**。
4. 再次全量 `ctest … -j6`：**84/84 passed，11.74s，exit0**。日志 `%TEMP%/clf_ui_round91_ctest_rerun.log`。
5. **结论口吻**：这是观察到的一次间歇失败，不是稳定可复现失败，也未被证明与UI改动无关到可忽略；本轮没有改背景shell实现/测试，没有删断言/重试包装或把第一次失败抹去。表现是wakeCallback被调用时读到的文件末行不总是`background_job_finish`（launch先于work已见true），怀疑落盘可见性与wake/测试读取竞态但未完成根因定位，保留为后续独立调查项。当前可声称“隔离1次+连续12次+全量复跑均通过”，不能声称首次即全绿无瑕。

## 三、七批主显示重点交付索引（最新，不回改历史）
1. `288e281` 默认隐藏成功内部簿记/失败必显；subagent只露description短标签，无prompt/raw JSON。
2. `7558615` rich默认隐藏thinking噪声；Ctrl+O/verbose按需显示并展开，Ctrl+T显式可见；legacy保留。
3. `9482d92` 完整≤24高信号小diff默认可见hunk/上下文/+−tone，不重复灰摘要；>24/不完整只标题（不是完整DiffCard）。
4. `aca86ba` Ctrl+O/verbose todo人话状态清单（后端规范化todos，前50、空/超限提示，默认仍隐藏）。
5. `b814e1f` execute_command默认标题后端实测紧凑耗时（ms/一位s/分钟），退出后行数前；未知-1不造。
6. `137700e` Ctrl+O/verbose execute_command完整command输入≤2KiB，多行对齐折行；默认短摘要不加噪。
7. `3c3bb4f` 安全输入扩search/read/list/echo/web（web仅METHOD URL，headers/body只隐藏提示）；真机发现search详情raw JSON噪声→OutcomeMeta保存后端明文content，默认仍标题统计，Ctrl+O明文命中+范围三行。

最新部分计数：AgentLoop52/40299；SearchContent5/336；ToolExecutor20/309；UiProjector17/491；Renderer17/318；Store13/249；PluginDomains9/52；其余全量84 targets（首次例外如上）。
最新报告 `.dsh/plans/test/报告-UI界面信息显示优化-只读工具详情降噪与输入范围.md`；前汇总 `…-主显示区丰富度与降噪六批更新.md`；证据各rich-*/README+PNG。

## 四、仍未完成
- 大diff>24 head12/tail6折叠提示/hunk导航/展开/60行预算/专用复制/滚动锚定仍未做；默认大diff仅标题统计，尚非完整DiffCard。
- 其它工具详细raw/结构化/安全输入（write/edit正文选择、ask等）未扩展；Markdown完整富文本未做；typed warnings未填/m_factsComplete等；web_fetch更多字段与失败真机边界；plain新renderer。
- V2 BackgroundShell无progress、observer错误重试取消/多工具真机仅1/2态/运行中tokens/并发压力等未完整；正式v1.0 90项未整体回填、无golden/人工UI-M。整体未完成保持active，不标blocked（非基础设施阻断，但上述间歇QA需后续独立调查）。
