# UI 界面信息显示优化 — 修复运行实测截图：助手正文自动换行不截断 + Markdown内联/表格降噪

- **日期**：2026-12-17；用户直接指令“修复”；v0.13.1；基线`b26dfb5`。
- **Goal**：原到120轮上限blocked；用户要求修复后按直接授权edit max120→140 rev12、resume rev13 active，objective追加“依据运行实测截图修复助手正文被截断并改善Markdown可读性/降噪”。整体仍未完成不标complete。
- **触发证据**：`.dsh/plans/test/screen/运行实测.png`（用户提供的真实CLFServer运行图；未跟踪文件，保持原样不提交）：助手长答复多处在右边缘被`…`截断（`CLFPathResolver / CLFConfi…`等）；大量反引号围绕标识符、原始Markdown表格`|项|内容|`/`|---|`直接铺出，阅读噪声高。工具行绿色✓/数量/耗时正常，非此次问题。

## 一、根因与生产修复
### 1.1 助手正文默认compact被截断（优先）
- 根因：Renderer `appendStyled` 在`!m_detailed`时总是`truncateToWidth`一行；Assistant块也使用同一compact路径，导致长答复/路径列表/表格行的尾部直接不可见，只有Ctrl+O detailed才换行。这是显示行为缺陷，不是终端/模型丢数据。
- 修复 `CLFTUI/CLFViewRenderer.cpp` Assistant分支：无论是否detailed/verbose，构造`bodyOptions=options; bodyOptions.m_detailed=true`渲染助手正文，让`wrapToWidth`按显示宽度（CJK aware）完整折行、续行无额外缩进（保留原正文布局）。默认compact、Ctrl+O、verbose都不再截助手正文尾部；用户提示回显、工具标题/摘要/失败行仍原compact规则，避免本次范围外改变。流式/缺m_lines fallback采用同一路径。仅显示，不改copyText/模型输入/落库。

### 1.2 助手Markdown内联代码/管道表显示降噪（轻量、保守）
- 内联代码：`simplifyMarkdownInline`对成对单反引号只去外壳，内容逐字保留；内联代码里的`**`仍绝不当强调删除；强强调仍仅偶数成对时去星，未闭合/`__`保持。
- 简单管道表：`splitMarkdownTableRow`/`isMarkdownTableSeparator`/`formatMarkdownTableRow`/`simplifyAssistantMarkdown`识别连续的表头行、分隔行（仅`-`/`:`/空白）、表体行；输出列以`  │  `排版、去外围`|`与`|---|`噪声，表头Muted灰（辅助层级），表体逐格净化/内联标记简化。转义`\|`按字面保留；列数不匹配/非合法分隔不认表；围栏代码内一律不处理原样保留，fence边界行保留。
- 仍是轻量显示清理，不是完整Markdown渲染器：不新增粗体/颜色、不解析链接/嵌套复杂表/动态列宽；copyText/m_lines原文与模型上下文不改；默认不加行，长表格单元内容随助手正文自然换行。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（更新旧紧凑截断断言+新增表显示测试） | **19 tests / 375 asserts PASS**（上批18/341；+1/+34） |
| `qa_CLFViewTerminalAdapter.exe`（更新Ctrl+O纯助手投影预期） | **8 tests / 100 asserts PASS**（上批85；+15） |
| 首次全量在旧Adapter预期处失败并修正测试 | 初次`qa_CLFViewTerminalAdapter`旧断言仍期待compact只有2行/无尾；属行为有意变更，更新为新预期后全过，非产品实测失败掩盖 |
| 最终全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.75s** exit0；CUAProcess6.62s通过 |
| `CLFCode.exe --version` | v0.13.1 exit0 |

关键断言：
- Renderer宽度20/40/80：助手正文即便compact也重组为原文无损、displayWidth≤w；窄到20仍保留末尾`ABCDEFGHIJ…`；用户/工具/失败摘要仍单行省略。默认compact和detailed助手结果同样完整，不存在只在Ctrl+O才不丢尾。
- Adapter端到端：1006字符助手final默认compact不再2行截断，而是很多行完整包含`ZZZTAIL`且每行≤80；Ctrl+O重渲后内容/行集合一致，blocks/revision不变，不造第二套；切回恢复。
- verbose：默认compact已经完整助手正文；verbose工具copyText完整但助手结果仍无丢失，detailed+verbose不重复打印。
- Markdown：`## 结论`→`结论`；`这是 **重点** 与 \`code **保留**\` 文本`→`这是 重点 与 code **保留** 文本`（反引号外壳去除但内联代码内部星号保留）；围栏内`int **pp=nullptr`原样；未闭合`**`/`__`原样；fallback同规则。
- 表：原始四行表→`项  │  内容`（Muted）/`定位  │  CLFServer 引擎`/`分支  │  master`，无原外框/分隔行；`tail **ok**`→`tail ok`；围栏里的伪表`| code | untouched |`/`|---|---|`原样未改；copyText逐字等于原始Markdown。

## 三、真实rich smoke48（开发者CUA，修复后新二进制）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。真实模型按请求不调用工具，输出包含两列表、内联反引号和超过200字单行中文说明（尾部`ANSWER_TAIL_MUST_SURVIVE`）。
- `testCLFCode/ui_test/results/rich-assistant-wrap-fix-smoke-20261217/assistant-wraps-full-tail-table-inline-clean.png`：默认主显示实际表格为干净两列`项 │ 内容`/`定位 │ CLFServer 的 HTTP 引擎，内含 CLFPathResolver / CLFConfigLoader / CLFLogger 和 CLFHttpServer`/`状态 │ 三阶段… master…7467204`，无`|---|`/原始反引号；长说明自动折为多行且**末尾`ANSWER_TAIL_MUST_SURVIVE`完整可见**，右侧没有原先`…`丢尾。默认未按Ctrl+O。`/exit`正常回PowerShell、窗口F4关闭、进程0。
- 注：该测试用户输入较长，顶部用户回显本身仍按紧凑规则有`…`且保留原反引号；这是用户自己的已输入提示，不是本次要修的助手最终答复。真实截图中无颜色，Muted表头tone由自动断言；颜色on时继承Normal/表头Muted仍正常。

## 四、边界与剩余
- 真机只默认rich NO_COLOR长中文+简单两列表+内联代码+尾标记；围栏、未闭合、下划线、转义表行、原样copyText、detailed/verbose等仅自动；未真机重新截原CLFServer会话（修复的是通用Renderer行为，同一路径新进程smoke48验证）。
- 仍非完整Markdown引擎；用户回显compact省略/原始标记未改；工具卡片摘要截断设计保留。历史三类非UI间歇观察保留；正式UI-M/golden/90项及V1/V2剩余范围仍未完成，不写阶段PASS。
