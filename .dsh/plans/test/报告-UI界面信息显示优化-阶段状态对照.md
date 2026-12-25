# UI 界面信息显示优化 — 阶段状态对照（2026-12-16，Round 36 复核更新；Round31 初版）

- **基线**：v0.13.1；`37d649c`（已与 origin/master 同步，工作区干净）
- **目的**：把设计 v1.2/测试 v1.0 的已落实现、真机/自动证据与未完成项放在一处，防止把部分实现误报为整体 PASS。
- **DiffCard 边界修复：CLFDiff 200 渲染行误标截断（2026-12-25，顶部最新；代码 `8c5b3d1`）**：`computeDiff` 达200可渲染行后先统计后续 `keepFlag` 行；`skippedLines==0` 不标截断/不追加 `... (0 lines omitted)` 误报；>0 才 true+marker。`qa_CLFCapabilities` 新增 S6b：修复前 15/91 有2 fail 复现，修复后 **15/94 PASS**（14/78→+1/+16）：500KB/3000行恰边界不截断、超1字节/1行即截断；改95行→恰200可渲染→!truncated无0 omitted；改96行→202可渲染→truncated且2 lines omitted。全量**85/85 passed 17.38s**。真机 color-on smoke54：真实 write_file 新建210行→默认 `✓ 新建 ui-trunc-smoke.txt` **无精确计数**；Ctrl+O 实际 `⎿ rendered lines exceeded 200`、`… 其余 169 行`、`185 + TRUNC-185`…`200 + TRUNC-200`、`… 详情已截断`。证据 `rich-diff-trunc-boundary-smoke-20261225` README+3PNG；报告 `报告-UI界面信息显示优化-diff截断边界误标修复.md`。**边界：真机仅>200行截断不显示数；恰200不误标由纯算法覆盖；截断详情仍旧32行preview（不是全部200 retained）；非阶段PASS。** 以下行内日期均为历史快照，最新以 `.dsh/PROGRESS.md` 顶部为准。
- **写操作 create/update 事实与新建/空文件摘要（2026-12-25，顶部最新；代码 `d84d35b`）**：`WritePreview.existed`捕获真实 `readFile` 返回→`PreparedCall.previewOperation=create/update`→成功写 `m_operation/m_path`（无文本 diff 的合法写也给真实 0/0/0 统计）；Projector 仅 `create&&Success` 用 `✓ 新建 path` 结果行（动作行仍 `⚙ write_file path`）、create 且0改动追加`· 空文件`，update/失败/旧无operation保持原 `✓ write_file …`。`qa_CLFToolExecutor21/335`（+15）、`qa_CLFUiProjector19/538`（+1/+17）；全量**85/85 passed12.33s**。真机 color-on smoke53：真实 write_file 新建2行→`✓ 新建 ui-create-smoke.txt · +2 -0 · 1 hunk`+原行号绿；新建空→`✓ 新建 ui-empty-smoke.txt · 空文件`；再 write_file 更新已存在→`✓ write_file … · +1 -1 · 1 hunk`原行号灰/绿/红，无新建误称；磁盘读回26字节两行/空0字节，/exit正常/窗口关/进程0/scratch删。证据 `rich-write-create-empty-smoke-20261225` README+2PNG；报告 `报告-UI界面信息显示优化-写操作新建与空文件摘要.md`。**边界：当前无删除工具，delete未做；binary未做；真机仅color-on单hunk新建2行/空/1行更新；非阶段PASS。** 以下行内日期均为历史快照，最新以 `.dsh/PROGRESS.md` 顶部为准。
- **大 diff 紧凑折叠第一阶段（2026-12-25，顶部最新；代码 `861e390`）**：`CLFToolOutcomeMeta`追加未裁剪完整预览事实 `m_diffFullLines/m_diffFullLineStyles`（旧 `m_diffLines` 32 行显示裁剪不改）；Projector仅成功/未截断/样式对齐/完整计数一致且 C>24 认证 `m_compactDiffFolded` 并改用完整详情；Renderer compact 前12改动行+`… 折叠 F 行改动 · Ctrl+O 查看详情`（F=C−18）+末6改动行，保留原数字行号文本/Added绿/Removed红；detailed/verbose全量无折叠提示。`qa_CLFToolExecutor21/320`、`UiProjector18/521`、`Renderer22/498`、`ViewStore13/251`、全量**85/85 passed20.29s**；真机color-on smoke52单文件 `write_file` +25 -0 C=25 实际绿行4..15+`折叠7`+绿行23..28；Ctrl+O见审计摘要/`@@`/context1..3/全部25 Added行无折叠提示，再次Ctrl+O恢复同hash；/exit正常/进程0/scratch删。证据 `rich-big-diff-fold-smoke-20261225` README+5PNG；见 `报告-UI界面信息显示优化-大diff紧凑折叠第一阶段.md`。**边界：仅单文件单hunk纯新增C25真机；设计全局60多文件预算 UI-DIF-03/create-delete-binary/跨hunk等未做，完整DiffCard/plain/复制锚定等仍缺；非阶段PASS。** 其下所有行内日期均为历史快照，最新状态以 `.dsh/PROGRESS.md` 顶部为准。
- **用户三项直接修订（2026-12-17，当前为准）**：①默认浅色摘要8→4行，余`+N`提示Ctrl+O完整；②撤回无行号diff显示，恢复原带数字行号预览/上下文/红绿tone，后端原文不改；③输入框长单行显示层软折（CJK aware/不劈UTF8/不插真实换行），光标跟随，完整尾部可见。新增qa_CLFInputWrap5/48；Renderer21/412、UiProjector17/497、全量**85/85 passed15.76s**；真机color-on smoke51四PNG实证输入3行并成功提交、前4+6折叠、恢复原号diff、Ctrl+O全显。旧阶段1的8行/阶段2无行号仅历史；软折模式原生鼠标选区装饰/IME未真机签认；非阶段PASS。见 `报告-UI界面信息显示优化-用户三项修订与输入框软换行.md`。
- **用户确认参考样式阶段2（2026-12-17，无行号显示已被用户撤回仅历史）**：Renderer统一diff显示：带行号后端预览→整行绿`+ 新`/红`- 旧`/Muted灰上下文，去行号噪声；compact/detailed一致，todo/原copyText不改，非完整DiffCard。Renderer21/416、全量84/84 11.84s；真机color-on smoke50小edit实际动作亮灰+绿结果+灰hunk/alpha+绿+BETA/红-beta。非阶段PASS；见 `报告-UI界面信息显示优化-统一diff红绿整行样式.md`。
- **用户确认参考样式阶段1（2026-12-17）**：工具卡三层=明亮中性主命令⚙→绿色✓结果摘要→Muted浅色预览；execute_command成功stdout默认前8非空行、超出`… +N行·Ctrl+O展开`；detailed/verbose全显不重复；旧块兼容。Renderer20/394、UiProjector17/497、Adapter8/101、全量84/84 15.49s；真机color-on smoke49像素证实中性亮灰/绿/灰三层及折叠。其他工具浅摘要/更多参考图细节仍后续；非阶段PASS。见 `报告-UI界面信息显示优化-三层层级工具卡与摘要预算.md`、设计补充已批准。
- **用户“修复”运行实测截图（2026-12-17）**：rich助手正文默认compact由单行截断改为完整自动wrap不丢尾；Markdown内联反引号外壳去除、简单管道表去外框/分隔以`列 │ 列`显示；围栏/未闭合/下划线/原文不改。Renderer19/375、TerminalAdapter8/100、全量84/84 11.75s；真机smoke48长中文说明尾`ANSWER_TAIL_MUST_SURVIVE`完整可见、表去raw标记。非完整Markdown引擎/非阶段PASS；见 `报告-UI界面信息显示优化-正文自动换行与Markdown表格.md`。
- **延长后连续第八批（助手正文Markdown轻量降噪）**：显示层去ATX标题#及成对**保留文字；围栏/内联代码/未闭合/__不改；copyText原文保留；非完整Markdown渲染器。Renderer18/341、全量84/84 11.86s；真机smoke47实际`结论/重点/小节`无原始标记且内联代码星号保留。见 `报告-UI界面信息显示优化-助手Markdown轻量降噪.md`。
- **延长后连续第七批（只读详情明文降噪+范围审计）**：safeInput扩search/read/list/echo/web(method+url，headers/body仅隐藏占位)；search/list OutcomeMeta保存已解析明文→Ctrl+O按真实行Muted显示、默认仍标题摘要；真机smoke45先发现raw JSON噪声，修复后smoke46 Ctrl+O见输入范围三行+18行真实命中无转义JSON。ToolExecutor20/309、Renderer17/318、全量84/84 34.73s；非阶段PASS；见 `报告-UI界面信息显示优化-只读工具详情降噪与输入范围.md`。
- **延长后连续第六批（详细输入丰富度）**：execute_command非CUA完整command→InvocationMeta safeInput≤2KiB→块m_inputText；Renderer仅Ctrl+O/verbose显示Muted输入全文/多行对齐，默认compact仍短摘要不加噪。ToolExecutor19/295、Renderer16/295、全量84/84 18.22s；真机smoke44默认`退出0·937ms·2行`+两行stdout，Ctrl+O见完整命令尾部折行。非阶段PASS；见 `报告-UI界面信息显示优化-命令完整输入按需审计.md`。
- **延长后连续第五批（主显示性能信息）**：execute_command默认标题追加后端实测紧凑耗时（ms/一位s/分钟），退出后行数前，未知-1不造；真机Sleep1200ms默认标题`退出0·1.4s·1行`+TIMING_OK；Renderer15/281、全量84/84 16.21s；其它工具耗时未改。非阶段PASS；见 `报告-UI界面信息显示优化-命令耗时与标题信息.md`。
- **延长后连续第四批（详细视图可读丰富度）**：todo_write成功后端规范化todos追加为OutcomeMeta事实（known/total/前50项）；Projector成功known以`已完成/进行中/待办 · 内容`人话状态tone替代raw JSON，默认仍隐藏；空/超50提示、净化自动。ToolExecutor19/289、Renderer14/265、全量84/84 11.85s；真机smoke42默认只见答复+待办面板1/3，Ctrl+O见三行可读状态无raw JSON。非阶段PASS；见 `报告-UI界面信息显示优化-todo详情人话清单.md`。
- **延长后连续第三批（主显示高信号丰富度）**：默认rich小diff≤24且后端计数完整/样式对齐/预览含全部改动时compact直接显示hunk/上下文/+−语义行，省重复灰摘要；>24/截断/漏改动/styles缺只标题统计，未做完整DiffCard折叠导航。Renderer13/240、全量84/84 11.60s；真机smoke41默认NO_COLOR edit_file +1/-1实际看到diff行、Ctrl+O无重复。见 `报告-UI界面信息显示优化-小diff默认高信号.md`。
- **延长后连续第二批（主显示降噪）**：rich思考行默认compact隐藏；Ctrl+T显式或Ctrl+O detailed/ui.verbose审计显示并展开已有snapshot；legacy保留。Renderer12/210、全量84/84 12.13s；真机smoke40默认echo只见摘要/done，Ctrl+O见Echo明细+Thought for18s+↓4行展开指示。非阶段PASS；见 `报告-UI界面信息显示优化-思考行按需显示.md`。
- **延长后首批（用户重点主显示区内容丰富度与降噪）**：新增 `m_compactHidden`：todo_write/compress_context成功簿记默认compact隐藏、Ctrl+O详细/verbose保留、失败异常必显；ToolExecutor子agent/unknown安全短标量替代raw JSON/prompt。Renderer11/200、ToolExecutor18/262、全量84/84 11.77s；真机smoke38默认无todo工具行但待办条在、Ctrl+O见`[OK] todo_write`、subagent卡`[OK] subagent 检查展示降噪`。仍非阶段PASS；见 `报告-UI界面信息显示优化-主显示区降噪与安全摘要.md`。
- **Round68补充**：真实subagent twotool一次响应两execute_command；F2真实目击 `运行中16s·执行工具execute_command·第1轮·1/2步·最近活动10s前`，完成typed 23s8399tok+正文/F2空/父解释、/exit正常。补多工具progress真机（仅1/2瞬时；模型自述耗时不作为证据）。见 `报告-UI界面信息显示优化-真实多工具进度真机.md`。
- **Round65 补强**：qa_CLFSearchContent边界自动：500触顶truncated/completefalse、300省略仍精确完整、2小行+1MiB大文件→跳过1大文件且completefalse下界。5 tests/336 asserts；全量84/84 11.72s；真机范围未变。见search_content报告边界更新。
- **Round64 更新**：search_content加入后端权威matchedLineCount/matchedFileCount/countsComplete：searchContent可选stats（去重文件集合），valid完整/下界判定；handler JSON追加三字段（additive模型可见）；ToolExecutor结构化meta；Projector完整`·N处命中·M文件`/不完整≥N+部分结果/零命中0处/未知省略。qa_CLFSearchContent4/327、ToolExecutor17/249、Projector17/491、PluginDomains9/52、全量84/84 11.84s；真机`[OK] search_content CLFActivityHub · 25处命中 · 2个文件`对照PowerShell25行2文件。仅完整低命中真机，其他自动；无阶段PASS。见 `报告-UI界面信息显示优化-search_content权威命中统计.md`。
- **Round62 补充**：真机web_fetch example.com不存在路径HTTP404：实际卡`[OK] … HTTP 404 · 577 B`，curl旁证404；后端transport success仍✓，UI不自行改判，真实状态可见。仅普通404/outcome Success；transport error/后端Failure/二进制截断等仍缺。见 `报告-UI界面信息显示优化-HTTP404真机边界.md`。
- **Round62 更新**：V1-B list_directory加入后端返回条目数事实：ToolExecutor解析handler content `[DIR]/[FILE]`逐条计数→meta；Projector标题`· N 项`（truncated ≥N；空目录0；失败/非约定/未知不造）。qa_CLFToolExecutor16/228、qa_CLFUiProjector16/477、全量84/84 12.57s；真机`[OK] list_directory src/CLFView · 16 项`对照PowerShell16条。仅普通目录真机，其余自动；search_content等stats仍缺；无阶段PASS。见 `报告-UI界面信息显示优化-list_directory条目事实.md`。
- **Round61 更新**：用户续做→max80 active；新增scheduler started/finished→AgentLoop逐工具progress（currentStep仅实际运行工具名、多工具completed/total逐工具推进；并行通知串行非递减）。qa_CLFAgentLoop52/40299（+2/+69，真实并行峰值2）连续5次PASS、全量84/84 14.05s；真机hookcheck F2实见`运行中·12s·等待模型·第2轮·最近活动0s前`→typed完成/F2空。多工具逐步仅自动Mock；BackgroundShell/tokens/错误重试等仍余。见 `报告-UI界面信息显示优化-多工具逐步进度observer.md`。
- **Round55 更新**：仅测试补真实AgentLoop observer两轮正常mock的6事件精确序列（Starting→WaitingModel1→ExecutingTool echo0/1→1/1→WaitingModel2→Finalizing2；tokens-1/lastActivity非递减；清空observer不再上报），qa_CLFAgentLoop50/40230 PASS，全量84/84 11.75s；不替代真机每阶段截图/错误重试取消路径。见 `报告-UI界面信息显示优化-AgentLoop观察者阶段序列测试.md`。
- **Round53 更新**：temp max_active4/autoWake off真机3条真实并发Completed：ActivityBar子代理3；F2三行真实progress按start升序（tripleA/B/C各自运行中·耗时·执行工具execute_command·第1轮·0/1步·最近活动）；三条typed完成顺序C(17s8188tok)→A(46s8089tok)→B(32s8097tok)各自正文不串无重复无legacy，F2空/活动条消失/无父自动合成。仅3条/off/NO_COLOR；4条/真实8行溢出/混终态/resume/重试未证。见 `报告-UI界面信息显示优化-三并发活动与通知真机.md`。
- **Round52 更新**：两真实并发subagent Completed：ActivityBar真2→1→0，typed按完成顺序longone(33s)→shorttwo(28s)，无重复/legacy双打；第一对quicksecond(4s)先于slowfirst(26s)。仅默认maxActive2/autoWake off/NO_COLOR；>2/真实8行溢出/自动重试/resume/tap压力仍未证。见 `报告-UI界面信息显示优化-并发类型化通知真机.md`。
- **Round51 更新**：真机真实空回答→Manager Failed `emptyreply`：NO_COLOR `[FAIL] 子任务结果 · emptyreply · 失败 · 1s`+灰诊断；color-on `✗…失败·1s`标题红Error+灰Muted诊断；无legacy重复，autoWake父解释。typed三终态Completed/Cancelled/Failed均有真机显示；Failed仅空回答路径，并发/重试/resume未证。见 `报告-UI界面信息显示优化-类型化失败通知真机.md`。
- **Round50 更新**：真实color-on `/subagent kill sub-d7259e4a` 取消运行中 `cancelcheck` → 即时typed `⏹ 子任务结果 · cancelcheck · 已取消 · 29s`（Warning黄）+灰色`已取消(kill)`正文；无legacy重复/无父自动答复/活动条消失。Cancelled真机补齐；Failed红、并发、重试、resume仍缺。详见 `报告-UI界面信息显示优化-类型化取消通知真机.md`。
- **Round49 更新**：typed通知color-on真机见正文继承标题绿色→正文tone改Muted，复测标题绿/正文灰；autoWake off typed即时显示后，下一条真实用户输入父模型答出子代理结果唯一标记 `ALPHA_PENDING_731`，pending notice交付保留。见 `报告-UI界面信息显示优化-类型化通知真机边界与颜色修复.md`。Failed/Cancelled着色/并发/重试/resume仍未真机。
- **Round48 更新**：§13.6 typed subagent completion tap 已实现并真机 Completed autoWake on/off：rich 独立 `SubagentNotice`块（`[OK] 子任务结果 · typedcheck · 完成 · 5s · 8113 tok`+4行正文，无legacy重复）；autoWake off仍显示。Failed/Cancelled仅自动；并发/重试/resume真机未证。详见 `报告-UI界面信息显示优化-类型化通知tap.md`。下列Round36旧表未包含本批。
- **Round47 更新（覆盖下列旧状态）**：用户批准只读补充后，真实 subagent progress observer 第一阶段已实现：AgentLoop→Task ProgressSink→Manager快照→Hub→F2真机显示 `执行工具 execute_command · 第1轮 · 0/1步 · 最近活动`，完成通知后F2空。仅真实 subagent、单工具批次有step/count；多工具只通用执行工具无计数；tokens恒省略；BackgroundShell无progress；Starting/WaitingModel/Finalizing无真机截图；typed通知tap仍未实现。详见 `.dsh/plans/test/报告-UI界面信息显示优化-真实进度observer第一阶段.md`。下列 V2 表/优先级为Round36旧基线，progress部分未包含本批更新。
- **总结论**：**目标未完成，goal 保持 active。** rich 新视图已在交互 TTY 默认路线真实可见并可用，Subagent/Background 两类真实 ActivitySource 已接入 ActivityBar/F2/`/tasks`；但 V1 的 plain/完整 DiffCard/详情分区/锚定、V2 的 progress observer/通知 tap、多工具 facts、配置组合与正式 90 项/人工 UI-M 均未完成。

## 一、按阶段对照

| 阶段/合同 | 已落地 | 证据 | 主要未完成（不能写 PASS） |
|---|---|---|---|
| **V0 基础** | `CLFTypes/CLFUiConfig`、`CLFViewTypes` v1、`CLFUiPolicy` 模式/颜色决策；配置解析缺省与模板 | 既有 V0 测试；本段 `qa_CLFConfigLoader` 等随全量通过；config README/模板 `c4ae5db` | 配置真机已测：默认/auto、`color=always`（无NO_COLOR→on绿）、`color=never`（无NO_COLOR→off ASCII）、`color=always`+NO_COLOR非空→off ASCII、`activity_bar=false`、`verbose=true`。未真机：`render_mode=legacy/plain`、`--no-color` CLI、非TTY always、Warning/Error/Muted逐色/主题无障碍 |
| **V1-A Store** | `CLFViewStore` 身份/终态冻结/流式 raw 净化/瞬态槽；ToolInvocation copyText 256KiB/块、8MiB/store 淘汰；CommandOutput blocks | `qa_CLFViewStore` 12 tests/224 asserts（本段最近实跑）；`qa_CLFViewTerminalAdapter` 含 CommandOutput 顺序 | 详情预算仅 ToolInvocation.copyText；未来 FileExcerpt/DiffCard 等未纳；未做按需只渲染可见窗口 |
| **V1-B Projector/ToolFacts** | 用户/助手/工具卡/TurnError/瞬态；execute_command/read_file facts+摘要；写操作 diff 计数/truncation/preview facts；web_fetch HTTP状态/实际接收body字节/flags+摘要；URL safeTarget | `qa_CLFUiProjector` 13 tests/421 asserts；`qa_CLFToolExecutor` 15/194；写/网页真实 CUA | search_content/list_directory 等统计未填；`m_factsComplete` 未置真；typed warnings 主要仍 legacy fallback；`m_safeInput`/安全详情未填；web_fetch 失败HTTP/binary/truncated/redirect 真机未测、失败状态不显示；Diff 仅旧预览事实非完整域 diff；其他事件/通知类型未覆盖 |
| **V1-C Renderer/接线** | 纯文本 Renderer；`CLFViewTerminalAdapter`→`CLFTerminal` view层；main effective Rich→新视图；legacy suppress；finishProgress摘要抑制；Ctrl+O 同store compact/detailed（第一版）；ui.verbose启动期内联；颜色 Success 绿实测 + buildStyledLine 32/33修复；命令响应捕获→CommandOutput 有序块 | 真实 CUA：只回复OK/read_file/写文件/VERSION/http200/verbose/help/tasks 等；`qa_CLFViewRenderer` 7/101、`qa_CLFViewTerminalAdapter` 8/85；报告链见 plans/test | **plain 新行式 renderer 未接（plain 仍旧路径）**；Ctrl+O detailed 仍原始安全summary/旧预览文本，不是 input/stdout/stderr/diff 分区；无 24/12/6/60 阈值折叠、增删着色、逐hunk展开、专用copyText去装饰；copyText专用复制/滚动锚定未做；颜色只实测 Success绿，Warning/Error/Muted 逐色真机未做；命令输入不回显；`/help` SGR剥成普通文本（已真机看完整命令段）；color auto/always 无NO_COLOR真机绿✓，never/NO_COLOR抑制真机 ASCII `[OK]` 无绿，但既有 FTXUI banner/状态栏仍有显式颜色（非整屏单色）；legacy颜色行为未变；rich API key等敏感路径脱敏边界未全面审计 |
| **写操作 diff 根因** | `CLFDiff::splitLines` 尾换行幽灵行修复；真实 11 字节 `alpha\nbeta\n` → `+2 -0 ·1 hunk`；Ctrl+O 只两行 | `qa_CLFCapabilities` 14/78；真实 CUA `rich-write-diff-eol-fix-20261216` | 只验证新建两行含/不含尾换行；edit_file/删除/重命名/二进制/CRLF/大 diff 截断未真机；DiffCard完整呈现未做 |
| **V2a Activity 合同/Hub** | `CLFActivity.hpp` §13.5 冻结；`CLFActivityHub` epoch/revision/旧忽略/dirty；`CLFActivityText` 词表/短标签/tokens/elapsed；`CLFActivityPanel` 排序/8行/溢出 | `qa_CLFActivityHub` 6 tests（断言数随并发调度变化）；`qa_CLFActivityText` 8/76；`qa_CLFActivityPanel` 4/43 | 并发/析构压力只部分；50上限/总数未强制；PRG真实采集未接 |
| **V2a 真实 ActivitySource** | SubagentManager 实现 ICLFActivitySource（epoch/rev/atomic active-only、launch/终态发布、外部notifier）；BackgroundShellManager 同样 | `qa_CLFSubagentActivity` 3/67；`qa_CLFBackgroundActivity` 2/55；相关旧回归全过 | fake child/runner 自动集成 + 真实 CUA 已证 1 子代理 +1后台同时 active 混合计数、F2两行Running按start升序、子代理先完成后后台仍1、后台完成全空；真实压力/析构晚到/取消即时 UI 清除未证；无 progress observer；无 Queued/Finishing 采集；所有 active 统一 Running；通知仍 legacy 非 typed tap；多 active>2/8行溢出未真机 |
| **V2a UI** | CLFRepl 注册两源、外部notifier→Hub dirty→PostEvent→UI主线程pump；ActivityBar `⚡ 子代理 N · 后台任务 M F2查看`；F2 空/active面板；`/tasks` 只读同投影；activity_bar=false 只隐藏摘要条；`/help` F2提示 | 真实 CUA：F2空态、真实subagent、真实后台job、**混合1子代理+1后台真计数/两行start升序/先子代理后后台递减至空**、activity_bar=false条隐藏F2仍可读、verbose=true真机原始安全summary缩进、/help有序CommandOutput、命令顺序修复（/tasks→回复→/tasks）；截图目录见各报告 | Progress phase/currentStep/iteration/steps/tokens/lastActivity 无真数据；`/tasks` 非自动刷新；多active>2、8行溢出真机、取消/退出 UI清除、确认/F12/F2/Ctrl+O组合、plain、混合activity_bar=false 未测；命令响应只真机测 /tasks /exit /help，其它命令路径通用自动；/help快捷键段仅文本断言覆盖（自动），未视觉滚到；命令输入仍不回显 |
| **V2b PRG/其他** | 仅纯格式化函数 + elapsed/age/clamp/tokens 词表 | `qa_CLFActivityText` 8/76 | 无真实 progress observer、无 source 采集、无 UI 绑定 phase/step；无 tokens 真显；无 act压力/typed notice tap/noticeId；不宣称 UI-PRG 整条 |
| **V3/DiffCard/其他** | 无（仅V1写摘要第一阶段） | — | 完整 DiffCard、Activity 通知类型化、其他工具 facts（search/list 等）、safeInput、正式 golden/人工 UI-M 签认：未做 |

## 二、本段累计验证基线（当前 HEAD）

- `cmake --build build --config Debug -j6`：exit 0（现有 getenv/未引用等告警；无新增跨目标失败）。
- Round36 复核全量 `ctest --test-dir build -C Debug --output-on-failure -j6`：**84/84 passed，11.76s**，exit0（最近代码/测试改动 e142478；其后为证据/文档）；`CLFCode.exe --version`：`v0.13.1`。
- 当前 `master` 与 `origin/master` 同步于 `db8eb4a`（颜色边界证据）；本轮只更新此状态文档/PROGRESS/索引，随后提交推送。
- 真实 TTY 证据目录（均为**开发者 CUA 冒烟，不是正式人工 UI-M 签认**）：见 `testCLFCode/ui_test/results/rich-*`：
  - rich-smoke-20261216（首版 reply/read_file、混排修复、Ctrl+O detailed/compact、color on）
  - rich-write-diff-smoke-20261216（首版+3观察）、rich-write-diff-eol-fix-20261216（修复后+2）
  - rich-web-fetch-smoke-20261216
  - rich-activity-smoke-20261216（subagent bar/F2完成清空）
  - rich-tasks-smoke-20261216（/tasks旧顺序观察）
  - rich-command-output-order-fix-20261216（修复后命令顺序）
  - rich-background-activity-smoke-20261216（后台任务）
  - rich-activity-bar-off-smoke-20261216（配置边界）
  - rich-verbose-help-smoke-20261216（verbose/help）
  - rich-mixed-activity-smoke-20261216（混合递减）
  - rich-color-never-smoke-20261216、rich-color-always-smoke-20261216、rich-color-always-nocolor-smoke-20261216（颜色边界）
- 历史观察项（如实保留）：`qa_CLFAsyncTaskManager` 旧 AB-10 偶发已由复跑过；`qa_CLFCuaWin32Windows` HT-02 line187 曾在 Round16 全量首跑失败一次、隔离及全量复跑通过，之后各轮未复现。

## 三、未完成项优先级建议（后续轮次）

1. **P0/V1 真实缺口**：plain 新 renderer 与非TTY；完整安全详情分区（input/stdout/stderr/file excerpt/diff）与专用 copyText/复制去装饰、滚动锚定；DiffCard 阈值/hunk折叠/增删颜色；typed warnings/safeInput；剩余工具 stats；web_fetch失败/redirect语义。
2. **P0/V2 真实缺口**：Progress observer（phase/currentStep/iteration/steps/tokens/lastActivityAtMs）由真实 Agent/Tool/Model 状态供给并接 UI；typed subagent completion tap/noticeId/已读；多active/取消/退出/压力 UI；50 cap。
3. **验证/签认**：逐条执行正式测试 v1.0 90项并仅据实回填；颜色/主题/NO_COLOR/终端宽度/CJK人工UX；golden/快照；人工 UI-M 签认。不得把现有开发者冒烟或部分自动测试写成全量/阶段 PASS。

## 四、Round 37 最终交接核对（2026-12-16）

- `git status -sb` 干净；`origin/master...HEAD` ahead/behind = `0 0`；最新提交 `3483a6b`（文档）；最近代码/测试提交 `e142478`（帮助快捷键断言），之后的提交均为真实冒烟证据/文档/配置说明。
- 冒烟清理：`Get-Process -Name CLFCode` → none（无遗留应用进程）；`%TEMP%/clf_ui_smoke*.json` 遗留临时配置计数 0；smoke 用 scratch `testCLFCode/ui_test/tmp` 已删；无 API Key/canary 入库。
- 证据清点：`testCLFCode/ui_test/results/rich-*` **14 个目录、35 张 png**（另有早期非 rich-* 结果的旧 UI 证据不计入本统计）；均为开发者 CUA 冒烟证据，不是人工验收签名。
- 最终全量自动回归（Round36 在相同代码/测试树实测）：**84/84 passed，11.76s**，exit0；`CLFCode.exe --version` → `v0.13.1`。
- 目标状态：**active，未完成，不能标记 complete**。无阻断性基础设施故障，只是剩余范围（plain、完整 DiffCard/详情、progress observer/typed notice tap、多 active 压力、配置组合实机、正式 90 项/人工 UI-M）尚未全部实现/签认；后续轮次继续或由人决定收口/延后。

## 五、结论

目标保持 active，不能标记 complete。后续继续优先真实缺口实现与正式证据；本文件为阶段性诚实盘点，不改代码/行为。
