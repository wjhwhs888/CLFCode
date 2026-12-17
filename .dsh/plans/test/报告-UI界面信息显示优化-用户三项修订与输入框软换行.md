# UI 界面信息显示优化 — 用户三项修订：摘要4行 / diff恢复原行号 / 输入框长文本软换行

- **日期**：2026-12-17；v0.13.1；基线`fa5003a`；用户直接逐条修订：①默认显示改4行，8行太长；②diff按原先显示行数处理，行号不要去，还原回去；③输入框内容没换行，长输入只能看一行末尾`…`。
- **范围**：这三项按用户最新明确指示覆盖此前阶段1的8行预算、阶段2的无行号diff显示。三层主命令→绿✓结果→浅色摘要仍保留；8行/无行号旧报告是当时历史证据，不冒充当前行为。整体目标未完成active，不阶段PASS。

## ① 默认摘要8行→4行
- `CLFViewTypes.hpp`：`CLFUiLimits::kCompactCommandPreviewLines` 8→**4**；旧`kCompactCommandInlineLines=2`仍仅兼容保留。
- Projector的execute_command成功stdout预览取前min(实际,4)个非空行Muted摘要，其余写`m_summaryHiddenLines`；Renderer compact实际显示`… +N 行 · Ctrl+O 展开`，detailed/verbose仍完整分区无假提示。失败前3行不受影响。
- 例：10行输出默认仅LINE-1..LINE-4 + `… +6 行 · Ctrl+O 展开`，绿色结果行仍`退出0 · 215ms · 10行`真实总行数，不误报4。

## ② diff恢复原先行号预览与tone
- 撤回`diffDisplayLine`/`hasDiffLineTones`显示变换（不再把`    2 + BETA`改成`+ BETA`/剥行号）。Renderer compact小diff和detailed/verbose都直接按Projector的`m_detailLines`原文本+tone输出；compact仍只跳过与标题重复灰统计摘要，≤24认证/大diff回落/详情预算不变。
- 真实输出恢复如`@@ -1 +1 @@`、`  1   alpha`灰、`  2 + BETA`绿、`  2 - beta`红；后端copyText原始终未改。测试从期望无号改为钉死后端原行号文本保留，防止再擅改。

## ③ 输入框长单行软换行（不改原文）
- **根因**：FTXUI `InputOption.multiline=true`仅支持真实'\n'多行；一条超过终端宽的长单行走原生 Input 横向滚动/省略，不软折，尾部和光标不可见。
- 新增 `CLFTUI/CLFInputWrap.hpp/.cpp`纯布局 `layoutInputDisplay(text,cursorPos,wrapWidth)`：按终端显示宽度软折ASCII/中文（CJK宽-aware，不劈UTF-8），'\n'才是真实换行并保留空行/尾随空行；'\r'仅绘制成空格。行struct存原文区间/logicalLine；光标字节映射到显示行及完整glyph，软边界光标去下一显示行行首，真实行尾/文末用尾随空格cell。未改第三方FTXUI。
- `CLFRepl.cpp`原`inputOpt.transform`捕获inputText/cursorPosValue：input非空且实际超宽时，用布局构建多行FTXUI元素（text/ hbox / focusCursorBar在光标glyph或尾部空格），返回vbox|frame；未超宽或宽度未知仍返回原state.element原生渲染。原始`inputText`与cursorPosValue不做任何插入/替换；回车提交仍是用户原单行文本，不增软换行符。
- 纯布局单测新target `qa_CLFInputWrap`；输入渲染/选区旧套件保持通过。

## 自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6`（CMake自动加CLFInputWrap.cpp/qa新target） | exit0 |
| `qa_CLFInputWrap`（新） | **5 tests / 48 asserts PASS**：短行/末尾光标、ASCII按宽分行/边界映射、CJK不劈UTF8、显式换行/空行/尾随换行/\r、空/越界/长中文全部 |
| `qa_CLFViewRenderer` | **21 tests / 412 asserts PASS**（上批416；移除了为被撤回无号格式加的断言，仍含恢复原行号回归） |
| `qa_CLFUiProjector` | **17/497 PASS**（9行→前4行+hidden5、3/1行全显、tone Muted） |
| `qa_CLFViewContract` / `Adapter` / `qa_CLFInputRender` / `qa_CLFInputSelection` | 6/49、8/101、3/7、3/25 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，15.76s** exit0；v0.13.1 |

## 真实color-on smoke51（开发者CUA，非正式）
- 启动仅移除继承NO_COLOR，无临时配置。真实键入256字符中英混合长提示：提交前输入框软折3行，完整尾`done。`和光标可见（`input-box-long-text-wraps-3-rows-tail-visible-caret.png`）；同一提示成功提交并执行，未加真实换行。
- 真实execute_command PowerShell LINE-1..10：默认仅前4行Muted灰+`… +6行 · Ctrl+O展开`、白亮动作、绿色结果实测215ms/10行（`default-command-summary-only-4-lines-6-folded.png`）。
- 真实edit_file临时文件beta→BETA：文件实际alpha/BETA/gamma；默认实际显示带原行号灰hunk/上下文`1 alpha`、绿`2 + BETA`、红`2 - beta`（`diff-restored-original-numbered-rows-color-preserved.png`）。
- Ctrl+O详细实际全10行stdout、stderr空、done、灰审计摘要、原行号绿加红删、思考行；`/exit`正常回PowerShell，关自建窗口，CLFCode进程0，临时文件已删。证据目录README+4PNG。

## 边界
- 真机：color-on长中英输入显示3行+完整提交；命令10行默认4+6；小edit +1/-1原数字行号红绿；Ctrl+O全显。
- 输入软折只显示层、无额外行数上限（超长会像显式多行一样暂增高输入区）。软折模式自定义元素未复刻FTXUI原生鼠标选区反色/内部光标框，拖选复制仅原生未超宽模式已由旧qa；真实IME组合窗口定位未签认。正常键入/粘贴/提交/移动的纯布局与既有输入回归已验，不将边界写成全保真。
- 未完成完整DiffCard、富Markdown、V2剩余、正式UI-M/golden/90项。历史非UI间歇观察保留。**不写阶段PASS或complete。**
