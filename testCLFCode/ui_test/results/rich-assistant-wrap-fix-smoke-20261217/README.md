# 运行实测截图修复真机复验 smoke48（2026-12-17）

- **触发证据**：用户提供 `.dsh/plans/test/screen/运行实测.png`（未改动、未纳入本提交）：真实CLFServer项目对话中，助手最终答复长行在右侧被`…`截断（如`CLFPathResolver / CLFConfi…`），同时大量内联反引号与Markdown表格竖线直接显示。
- **修复重点**：rich助手正文默认compact也按终端宽度自动换行不丢尾；内联反引号外壳与简单管道表语法显示降噪。copyText/原文/模型输入/落库不改。
- **构建**：v0.13.1，基线`b26dfb5` + 本轮CLFViewRenderer生产改动；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。

## 真实观察
- 请求模型不调用工具、仅输出指定Markdown：两列表（项/内容、两数据行，含内联代码）＋一超200字中文长句（含反引号标注、不主动换行，尾部`ANSWER_TAIL_MUST_SURVIVE`）。
- `assistant-wraps-full-tail-table-inline-clean.png`：默认rich主显示实际可见：
  - 助手表格成清晰两列：`项  │  内容`、`定位  │  CLFServer 的 HTTP 引擎，内含 CLFPathResolver / CLFConfigLoader / CLFLogger 和 CLFHttpServer`、`状态  │  三阶段改造全部完成，分支 master，最近提交 7467204`——无外层原始`|`/`|---|`分隔噪声、无内联反引号包壳（表头Muted灰需自动tone断言，NO_COLOR图无色）。
  - 长说明文字自动分成多行，行宽均在终端内；**尾部`ANSWER_TAIL_MUST_SURVIVE`完整可见**，无原先右侧`…`截断，没有丢字。
  - 用户请求回显仍为原Markdown原文，且长用户输入仍按原紧凑规则省略——本轮按诊断只改助手正文，未改用户输入回显；不把用户提示词误当最终答复。
- `/exit`正常回PowerShell，窗口F4关闭，CLFCode进程0。证据本目录README+1png。

## 边界
- 真机覆盖默认rich、无Ctrl+O/verbose、无颜色、长中文自动wrap、两列表＋内联代码、最终尾标记保留；围栏代码/未配对星号/下划线/简单表格转义与Muted表头由自动测试，不冒充实机。截图原图是用户产物，仅引用不改/不自动提交。
- 轻量Markdown非完整富文本引擎：只处理ATX标题、明确成对`**`、成对单反引号内联代码去装饰、简单无嵌套管道表外框/分隔行；不解析链接、嵌套表、粗体/斜体着色、列宽动态对齐等。自动换行按显示宽度（CJK aware），极长连续ASCII无空格可能按字符边界硬换行；copyText仍是原文。
- 无正式UI-M/golden/90项整体回填/阶段PASS；历史非UI间歇测试观察保留；整体目标未完成active。
