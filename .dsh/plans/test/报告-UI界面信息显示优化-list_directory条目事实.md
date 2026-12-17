# UI 界面信息显示优化 — V1-B list_directory 后端条目数事实与摘要

- **日期**：2026-12-16（Round62）
- **基线**：v0.13.1；`f4aa68e`（Round61多工具逐步progress）
- **依据**：§13.1 list_directory 专属 `entryCount`=后端实际返回条目数（文件+目录）、`truncated`；不完整用 `≥N`，零命中/空目录合法0，失败/未知不造；Projector只读结构化事实，不从模型文本猜。

## 一、生产改动
- `CLFTypes/CLFToolFacts.hpp` `CLFToolOutcomeMeta` 追加：`int m_listEntryCount=-1; bool m_listTruncated=false; bool m_listCountsComplete=false;`（只追加）。
- `CLFCore/CLFToolExecutor.cpp` 新后端域 `enrichListDirectoryFacts(meta,resultJson)`，仅在 `finalize` handler正常、`toolOk && name=="list_directory"` 调用：
  - 解析handler成功JSON的 `content` 字符串；handler逐条生成 `[DIR]  name\n` / `[FILE] name\n`，ToolExecutor属后端域，按约定前缀逐行计数**实际已返回条目**（文件+目录同计，不读模型文本/不扫描目录二次）。
  - 成功空content→0且countsComplete=true（真空目录合法0）；非空但没有任何约定条目行→保留未知（-1/false），不冒充0/完整。
  - 可选JSON `truncated=true`（handler当前无截断上限；为未来预留）→ m_listTruncated=true，但已返回清单计数仍精确，可作 `≥N` 下界；countsComplete=true仅表示“已解析返回清单”，不表示全集完整。
  - 失败/非JSON/缺content→不填保持-1/false。
  - **不改 handler 输出、content 原文、模型可见工具结果JSON、文件系统语义**。
- `CLFView/CLFUiProjector.cpp` title摘要（Success且entryCount≥0且countsComplete）：完整 `· N 项`；后端声明truncated→`· ≥N 项`；未知/不完整省略不造。其余工具卡摘要/标题顺序不变，list_directory目录正文仍由原模型结果通道处理（rich compact只见摘要，不改变结果内容）。

## 二、自动验证
环境VS18 Debug v0.13.1。
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6`（list facts目标/full） | exit0 |
| ToolExecutor（扩写）`qa_CLFToolExecutor.exe` | **16 tests / 228 asserts PASS**（原15/208；+1 test/+20 asserts） |
| Projector（扩写）`qa_CLFUiProjector.exe` | **16 tests / 477 asserts PASS**（原15/463；+1 test/+14 asserts） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，12.57s** exit0 |
| `--version` | v0.13.1 exit0 |

断言摘要：
- ToolExecutor合成真实格式handler JSON：`[DIR] sub`+`[FILE] a.cpp`+`中文名`→entryCount3/countsComplete/未截断；工具结果m_content与handler JSON逐字相同（模型可见未改）。空content→0/countsComplete。`truncated=true`混合2条→entryCount2/truncated/countsComplete（可≥N）。失败JSON与`"garbage-not-list-format"`→-1/false/false不造。
- Projector：`✓ list_directory src · 3 项`；truncated→`· ≥2 项`；真空目录→`· 0 项`；count -1或countsComplete false→仅`✓ list_directory src`不显示数；compact lines仍empty（不从raw JSON/目录原文造）。
- 既有全部84 targets回归通过；无新副作用。

## 三、真实rich CUA smoke34（开发者非正式）
- 默认本地配置 rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；无临时配置；`f4aa68e`+本轮代码的新二进制。
- CUA真实请求模型只调用一次 `list_directory(path="src/CLFView")`。PowerShell旁证 `@(Get-ChildItem -LiteralPath 'src/CLFView').Count` = **16**（16个.cpp/.hpp）。
- `list-directory-count-16.png`：真实工具卡 **`[OK] list_directory src/CLFView · 16 项`**，随后模型答`entry-count: 16`。条目数与真实目录一致；rich不刷目录原文。`/exit`正常回PowerShell/窗口关/进程0。证据 `testCLFCode/ui_test/results/rich-list-facts-smoke-20261216/`（README+1png）。

## 四、边界/剩余
- 真机只普通16文件目录；混合DIR/FILE/中文名、空目录0、truncated≥N、失败不造由自动覆盖，不冒充实机。Toctou：handler返回与实际目录随后变化可能不一致，摘要只针对已返回结果；handler未来提供truncated字段当前无实际生产，≥N分支仅合成自动，非真实截断目录证据。
- search_content matchedLineCount/matchedFileCount/countsComplete仍未做；m_factsComplete仍false；其它工具facts/warnings/safeInput仍缺；完整DiffCard/锚定/plain等剩余同Round60交接。无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
