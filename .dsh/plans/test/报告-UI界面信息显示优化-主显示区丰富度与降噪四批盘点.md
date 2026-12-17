# UI 界面信息显示优化 — 主显示区内容丰富度与降噪（延长后四批盘点）

- **日期**：2026-12-16；Round84/120；v0.13.1；用户重点：“界面的信息显示，尤其是主显示区的内容丰富度与降噪”。
- **Goal**：用户明确“延长，恢复目标继续”→max80→120，objective追加重点；当前active rev10 roundsStarted84/120 armed。整体目标仍未完成，不标complete/不写阶段PASS；本轮为新鲜全量核验+阶段盘点，无代码改动。

## 一、Round84新鲜核验
- 起始HEAD `aca86ba`，最后生产/测试同commit；`master==origin/master`0/0，worktree clean。
- 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` → **84/84 passed，11.69s** exit0；`CLFCode.exe --version`→v0.13.1。
- 卫生：CLFCode进程0；`%TEMP%/clf_ui_smoke*.json`遗留0；证据 `rich-*` **36目录/73PNG**，全部开发者CUA/自动，不是人工签收。

## 二、延长后四批真实交付（按提交）
### 1. `288e281` 默认主显示降噪 + 标题安全短标签
- `m_compactHidden`：成功内部簿记todo_write/compress_context默认compact不绘制（运行中安静、失败/取消等异常必显）；Ctrl+O detailed/ui.verbose仍可审计，Store sameBlock含field，普通工具不误隐藏。
- `makeInvocationSafeTarget`：subagent只露description单行≤55B，不把prompt/raw JSON搬标题；todo/compress空target；unknown对象只取安全标量或省略；CUA既有摘要不变，命令以`{`开头不误伤。
- 自动：Renderer11/200、ToolExecutor18/262、全量84/84 11.77s。真机smoke38：默认todo工具行/raw todos JSON不见但底部业务待办面板仍在；Ctrl+O仍见簿记；真实subagent卡`[OK] subagent 检查展示降噪`无raw prompt；typed完成正常。

### 2. `7558615` rich思考行按需显示
- rich默认compact不绘制`Thought for… · 内部推理片段`；Ctrl+O detailed/ui.verbose=true自动显示并展开既有snapshot thinking；用户Ctrl+T显式compact可见；legacy非rich原行为。只门控绘制，不改推理/快照/脱敏。
- 自动：Renderer12/210，全量84/84 12.13s。真机smoke40：默认echo回合只见`[OK] echo QUIET_THOUGHT_OK`/done；Ctrl+O实际出现`Echo: {"message":"QUIET_THOUGHT_OK"}`及`Thought for18s…`/`↓4 lines below`展开指示。

### 3. `9482d92` 高信号小diff默认可见（真机+自动）
- `m_compactDetailVisible`仅Projector认证：成功写diff、后端完整计数、styles对齐、总改动>0≤24、预览包含全部+/-改动。默认compact显示hunk/上下文/Added/Removed语义tone行，省重复灰统计摘要；>24/截断/漏改动/styles缺只标题统计，不铺开/不冒充完整。
- 自动：Renderer13/240，全量84/84 11.60s。真机smoke41默认rich NO_COLOR verbose off真实edit_file beta→BETA：默认直接见`[OK] edit_file … · +1 -1 ·1 hunk`、`@@ -1 +1 @@`、`1 alpha`、`2 + BETA`、`2 - beta`、edited；Ctrl+O额外审计摘要/思考无重复。>24折叠/hunk导航仍未做，不是完整DiffCard。

### 4. `aca86ba` Ctrl+O todo详情人话清单
- `CLFTodoFactItem`+OutcomeMeta todo known/total/items；ToolExecutor仅成功todo_write解析handler规范化todos，略空content，详情前50、total保留，模型JSON/业务/落库不改。
- Projector成功known以`已完成 · 内容` Success / `进行中 · 内容` Warning / `待办 · 内容` Muted / 未知状态替代raw JSON详情；默认仍隐藏；内容净化控制符/换行，空清单`（空清单）`，超50提示另有N项。
- 自动：ToolExecutor19/289（+1/+27）、Renderer14/265（+1/+25），全量84/84 11.85s。真机smoke42真实todo_write create三项：默认只答复+底部待办面板1/3；Ctrl+O实际`[OK] todo_write`+`已完成·评估旧详情`/`进行中·展示人话清单`/`待办·收尾`，无raw JSON。

## 三、最新自动计数
AgentLoop52/40299；SearchContent5/336；ToolExecutor19/289；UiProjector17/491；PluginDomains9/52；ViewRenderer14/265；ViewStore13/249；TerminalAdapter8/85；SubagentActivity5/123；SubagentManager14/169；ActivityText8/76；ActivityPanel4/43；AsyncTaskManager19/339；全量84 targets。历史偶发qa观察保留，复跑均通过。

## 四、当前剩余（重点相关+全局）
- **主显示进一步**：完整DiffCard大改动>24的head12+folding+tail6/hunk导航/60行预算/展开/专用复制/滚动锚定仍缺；默认大diff只标题统计。详细视图其它raw审计仍可进一步结构化（web/search/list/files），assistant模型Markdown/富文本未在新rich完整渲染；模型最终正文中的Markdown/推理步骤不裁剪；typed结果正文与父autoWake自然语言重复属模型措辞/提示层，本轮未改。
- **V1其余**：typed warnings实际未填/m_safeInput/m_factsComplete等；web_fetch headers/finalUrl/title/HTML转文字及更多失败/binary/trunc真机边界；plain新renderer；详情非最终黄金版。
- **V2**：BackgroundShell无progress；多工具progress真机仅1/2态；observer错误重试取消触顶未完整；运行中tokens未知；4条/真实8行溢出/混终态/自动重试/resume/tap压力等未真机。
- **正式**：测试v1.0 90项未整体执行/逐条回填；无golden、无人工UI-M。开发者CUA/自动84 targets不等于正式验收。整体目标未完成，保持active。

## 五、证据/报告入口
报告目录 `.dsh/plans/test/`：`报告-UI界面信息显示优化-主显示区降噪与安全摘要.md`、`…-思考行按需显示.md`、`…-小diff默认高信号.md`、`…-todo详情人话清单.md`、本盘点。证据目录 `testCLFCode/ui_test/results/rich-display-noise-smoke-20261216`(3png)、`rich-quiet-thought-smoke-20261216`(2)、`rich-small-diff-default-smoke-20261216`(2)、`rich-todo-detail-readable-smoke-20261216`(2) 各含README；旧证据保留不覆盖。
