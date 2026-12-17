# UI 界面信息显示优化 — 助手最终答复 Markdown 标题/强强调轻量显示降噪（延长后连续第八批）

- **日期**：2026-12-16；v0.13.1；基线`a50602b`；用户重点：主显示区内容丰富度与降噪。
- **依据**：真实早期smoke40最终答复直接显示`**逐步推理：**`等Markdown记号噪声；批准设计§3.1/§3.5指出助手正文为主体、Markdown渲染保持/迁入view层。完整Markdown富文本未实现前，本轮仅做保守显示层语法降噪：去掉明确ATX标题前缀与成对强强调星号；不碰代码/未闭合/下划线标识；copyText原样保留不改答案/落库。
- **结论**：rich Renderer对Assistant块显示行运行轻量清理，默认compact与detailed/verbose共享；真机实际最终答复`## 结论/### 小节 ###/**重点**`显示为`结论/小节/重点`，内联代码`code **保留**`保持；用户原文和copyText未改。

## 一、生产改动
- `CLFTUI/CLFViewRenderer.cpp` 匿名辅助：
  - `isMarkdownFenceLine`：行前最多3空格后以三个反引号开头→围栏边界；在Assistant块逐行跟踪`inFence`，围栏行本身保留（代码块可视化边界），围栏内任何行一律不改。
  - `simplifyMarkdownInline`：统计反引号内联代码之外的`**`次数；仅当次数≥2且为偶数时成对去掉这些星号，文字保留；未闭合/奇数保持原样；不处理单星号斜体或`__`下划线（避免破坏snake_case/代码标识）。
  - `simplifyMarkdownLine`：非围栏行若是1–6个`#`加空白的ATX标题，去前导`#`与空白及可选闭合`#`（仅闭合#前有空白时）；正文内C#等不受影响；标题内容再做成对strong去星。
  - Assistant分支：m_lines非空时对显示副本逐行清理再appendBodyLines；无m_lines旧/流式fallback按copyText分行同样清理并appendStyled。仅显示副本改变，不修改block.m_lines/m_copyText/作者原文/用户消息/模型输入/持久化。
- 不新增配置、不改色彩/布局/其它块类型；普通`*`、未配对、反引号内、围栏内原样；仍是轻量降噪而非完整Markdown富文本。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（新增第18测试） | **18 tests / 341 asserts PASS**（上批17/318；+1/+23） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.86s** exit0；本轮BackgroundShell通过 |
| `CLFCode.exe --version` | v0.13.1 exit0 |

断言（compact与detailed各跑一轮）：`## 结论`→`结论`不含`## 结论`；`这是 **重点** 与 \`code **保留**\` 文本`→`这是 重点 与 \`code **保留**\` 文本`（只去粗体星号，代码原样）；`int **pp = nullptr;`在围栏内保持；`### 小节 ###`→`小节`；未闭合`普通 **未闭合`保持；`prefix __bold__ 不改`保持；围栏边界行保留。block.m_copyText逐字等于原始Markdown。无m_lines fallback同样清理且保留代码。既有Renderer/Store/Projector全部回归通过。

## 三、真实rich smoke47（开发者非正式）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。真实模型按请求不调用工具，直接输出Markdown原文。用户回显保留raw Markdown，助手最终答复真实显示：`结论`、`这是 重点 与 \`code **保留**\` 文本`、`小节`、`- 列表项`。没有`##`/`###`前缀或粗体星号噪声；内联代码里的`**保留**`仍在；无颜色NO_COLOR图下为普通文字，未新增富样式。`/exit`正常回PowerShell、窗口F4关闭、进程0。证据`testCLFCode/ui_test/results/rich-assistant-markdown-smoke-20261216/`（README+ `assistant-heading-strong-cleaned-code-preserved.png`）。

## 四、边界
- 真机仅ATX两级标题/成对较强强调/内联反引号代码/列表；围栏代码块、未闭合、`__`下划线、fallback及copyText原文由自动。不是完整Markdown渲染器：不设置粗体/标题颜色，不改斜体/表格/链接/任务列表，不处理`~~~`围栏；模型文本中真正需要的星号可能仅因偶数成对被去，这是轻量显示限制，原文copyText/落库保留。
- Round91曾观察BackgroundShell BP-06一次间歇失败（独立记录）；本轮UI改动后的全量ctest84/84通过，不抹去先前观察。无正式UI-M/golden/90项整体回填/阶段PASS；整体未完成active。
