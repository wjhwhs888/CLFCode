# 助手Markdown标题/粗体语法轻量显示降噪 smoke47（延长后连续第八批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`a50602b` HEAD + 本轮Renderer助手Markdown轻量显示降噪；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。

## 真实观察
- 用户消息中要求“不调用工具、不解释，只原样输出Markdown：## 结论 / 这是 **重点** 与 `code **保留**` 文本 / ### 小节 ### / - 列表项”。输入区/用户回显仍原样保留Markdown原文（正确，不可改用户原文）。
- `assistant-heading-strong-cleaned-code-preserved.png`：真实助手最终答复在默认rich主显示实际为：
  ```
  结论
  这是 重点 与 `code **保留**` 文本
  小节
  - 列表项
  ```
  可见ATX标题标记`## `已不在助手显示中、成对粗体星号`**重点**`只显示文字`重点`；列表文字保持；内联反引号代码中的`**保留**`与反引号原样保留，未误删代码中的星号。用户回显的原始Markdown仍在，方便对照。无raw控制码/无额外说明/无工具干扰。
- `/exit`正常回PowerShell，窗口F4关闭，CLFCode进程0。证据本目录README+1png。

## 边界
- 真机证明ATX `##`/`###`标题前缀去除、成对`**重点**`去除、内联代码保留、列表行保持；围栏代码块、未闭合`**`保持、下划线`__bold__`不改、copyText原文不改由自动测试，不冒充实机。真机未展示三反引号围栏；本轮未调用工具。
- 不是完整Markdown渲染器：不加粗/标题颜色、不处理斜体/表格/链接；仅轻量显示降噪。无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
