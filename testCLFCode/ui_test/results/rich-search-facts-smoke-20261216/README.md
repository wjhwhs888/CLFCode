# search_content 后端权威命中统计 → rich标题（Round64 smoke36）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1，`7ecf958` HEAD + Round64 search stats代码；默认本地rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；无临时配置。
- **独立旁证**：PowerShell `Select-String -Path src/CLFView/* -SimpleMatch 'CLFActivityHub'`：命中 **25行**，`Path -Unique` **2文件**（CLFActivityHub.cpp 18行、CLFActivityHub.hpp 7行）。

## 实际观察
- `search-content-matched-25-lines-2-files.png`：真实CUA请求模型只调用一次 `search_content(pattern=CLFActivityHub,directory=src/CLFView)`，不传fileTypes。rich工具卡实际：
  **`[OK] search_content CLFActivityHub · 25 处命中 · 2 个文件`**
  模型最终答 `matched-lines: 25, files: 2`。命中行/文件数与PowerShell独立统计一致；rich compact只显示摘要，不刷命中原文。/exit正常回PowerShell、窗口关。

## 边界
- 真机只完整低命中场景；500行触顶→≥N/部分结果、零命中→0处命中、中断/跳过大文件→complete=false等下界/不造仅自动，不冒充实机。
- handler JSON追加 `matchedLineCount/matchedFileCount/countsComplete` 三个只读统计字段，原content/文本语义不变；这是与一些旧facts不同之处：**模型可见handler JSON也会多这些字段（additive）**，模型可据真实统计答数。未改工具匹配语义/忽略规则/截断阈值。
- 无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
