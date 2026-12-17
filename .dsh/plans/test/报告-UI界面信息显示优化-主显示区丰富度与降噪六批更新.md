# UI 界面信息显示优化 — 主显示区丰富度与降噪六批更新（Round87最新核验）

- **日期**：2026-12-16；Round87/120；v0.13.1；用户重点“主显示区的内容丰富度与降噪”。Goal active rev10 roundsStarted87/120 armed；整体未完成不标complete/阶段PASS。
- 本文件续接 `…-四批盘点.md`，补第5/6批与最新全量核验；旧证据保留不改。

## 一、Round87新鲜核验
- 起始HEAD `137700e`，最后代码/测试同commit；`master==origin/master`0/0，worktree clean。
- 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` → **84/84 passed，11.72s** exit0；`--version` v0.13.1。
- 卫生：CLFCode进程0；temp smoke配置遗留0；`rich-*` **38目录/76PNG**，全是开发者CUA/自动证据，不是人工签收。Round87仅核验/文档无代码改动。

## 二、第5批 `b814e1f` execute_command默认紧凑耗时
- Projector `formatToolDuration`：<1s→`Nms`避免短命令吞成0.0s；<60s→一位小数秒；≥60s→整数`Nm`/`NmNs`。仅后端实际duration≥0显示；fallback/未知不造。
- execute_command成功标题顺序`退出码 · 耗时 · 行数/无输出`，耗时在退出后行数前；ProcessExit失败退出后追加；其它非成功有实际耗时也显示；其它工具未改、不增行、不改outcome/模型。
- 自动：`qa_CLFViewRenderer`15/281（+1/+16），UiProjector17/491，全量84/84 16.21s。断言42ms、12.3s、1m5s、失败1.5s、-1不造。
- 真机smoke43默认NO_COLOR/off真实Sleep1200ms→标题实际`退出 0 · 1.4s · 1 行`；短stdout `TIMING_OK`内联，最终timed；/exit正常进程0。

## 三、第6批 `137700e` Ctrl+O/verbose完整命令输入按需审计
- `makeInvocationMeta`仅非CUA execute_command解析command填充`m_safeInput`完整命令≤2048B UTF8安全，超限带`…（输入过长已截断）`；其他工具不填；CUA/subagent prompt不泄；Started/Finished都有。
- CLFViewBlock追加`m_inputText`；Store sameBlock纳入；Projector仅detailAllowed且非空净化携带；Renderer仅detailed/verbose以Muted `输入:`首行+续行对齐自动wrap显示，控制符按既有净化转可见文本；默认compact不显示全文/不重复标题第二份，stdout去重逻辑不变。
- 自动：ToolExecutor19/295（+6）、Renderer16/295（+1/+14），Store13/249、UiProjector17/491；全量84/84 18.22s。多行完整脚本、3000字节截断标记、prompt safeInput空、compact无输入/详情显示/ESC净化/Muted tone均断言。
- 真机smoke44默认NO_COLOR/off真实execute_command Sleep700ms两行stdout：默认卡`退出 0 · 937ms · 2 行`+INPUT_AUDIT_OK/SECOND_LINE内联+inspected，无完整输入/raw JSON；Ctrl+O实际显示完整`输入: powershell … SECOND_LINE"`折行到尾+stdout/inspected+思考；/exit正常进程0。937ms为真实<1s毫秒格式列证。

## 四、六批合并观察（含1–4批见四批盘点）
- 默认降噪：成功内部簿记隐藏、subagent安全标签、默认隐藏thinking、最小diff高信号仅完整≤24、默认标题only短摘要与短stdout；Ctrl+O/verbose按需提供更多：簿记原文、完整输出、思考、真实耗时/完整命令/todo人话清单。
- 最新部分计数：AgentLoop52/40299；SearchContent5/336；ToolExecutor19/295；UiProjector17/491；Renderer16/295；Store13/249；PluginDomains9/52等；全量84 targets。
- 各批真机证据：`rich-display-noise-smoke-20261216`(3)、`rich-quiet-thought-smoke-20261216`(2)、`rich-small-diff-default-smoke-20261216`(2)、`rich-todo-detail-readable-smoke-20261216`(2)、`rich-command-duration-smoke-20261216`(1)、`rich-command-input-audit-smoke-20261216`(2)，均含README并保留在 testCLFCode/ui_test/results/。

## 五、剩余（未完成，不写PASS）
- 大diff>24 head12/tail6折叠提示/hunk导航/展开/60行预算/专用复制/滚动锚定仍未做；默认大diff只标题统计，不是完整DiffCard。
- 详情输入本轮仅execute_command；其他工具完整安全输入未填；其它raw审计未结构化；Markdown完整富文本未迁入rich；typed结果+父autoWake重复属模型措辞未改。
- V1其它：typed warnings实际未填/m_factsComplete、web_fetch更多字段/失败边界、plain新renderer等；V2 BackgroundShell无progress、observer错误重试取消/多工具真机仅1/2/运行中tokens/压力边界；正式测试v1.0 90项未整体回填、无golden/人工UI-M。历史偶发观察保留，复跑通过。
- 整体目标远未完成；目标保持active，不标complete/blocked（无基础设施阻塞）。
