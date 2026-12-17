# UI 界面信息显示优化 — 只读工具详情明文化 + 输入范围按需审计（延长后连续第七批）

- **日期**：2026-12-16；v0.13.1；基线`9209efd` docs/`137700e` code；用户重点：主显示区内容丰富度与降噪。
- **来源**：第6批仅execute_command有完整输入审计。扩到只读关键工具时，真机smoke45 Ctrl+O发现search_content之后仍铺handler raw JSON（转义\\n/统计字段）噪声；本轮同时修复search/list详情改用后端已解析明文content，并扩safeInput范围。默认compact仍只摘要。

## 一、生产改动
### 1.1 安全输入扩展（仅明示Ctrl+O/verbose审计层）
`CLFCore/CLFToolExecutor.cpp` 抽出`buildSafeInvocationInput(call)`，`makeInvocationMeta`仅非CUA填m_safeInput，总限2KiB UTF8安全超限标记不变：
- execute_command：保持完整command（前批）。
- search_content：`pattern: …`/`directory: …`/`fileTypes: …`只列实际提供的字符串字段（完整搜索范围，默认标题只有pattern）。
- read_file：path + 实际提供的offset/limit整数。
- list_directory：`path: …`。
- web_fetch：`METHOD url`（method默认GET、大写）；若headers非空对象或body非空字符串，只追加`\n（headers/body 不在详情中显示）`占位，绝不把Authorization token/body带入详情，也不冒充完整请求。
- echo：`message: …`有助于调试；未知/todo_write/subagent prompt不填；CUA isCua不填。
### 1.2 Ctrl+O search/list明文详情，替代raw JSON
- `CLFTypes/CLFToolFacts.hpp` OutcomeMeta追加 `m_searchContentKnown/m_searchContent`、`m_listContentKnown/m_listContent`（只追加）。
- `enrichSearchContentFacts`在已校验stats成功时若JSON.content为string→known=true保存原文；`enrichListDirectoryFacts`在校验目录条目合法后保存已返回content（允许空清单known=true/content空）。失败/未知不设；模型可见原JSON/业务/落盘完全未改。
- `CLFUiProjector`成功且known：search/list的m_copyText=sanitizeUntrusted(明文content)，detailFromFacts=true阻止raw summary回退；默认compact仍仅标题摘要，不展示命中行/目录。Renderer已有detailed/verbose按真实换行显示Muted文本，无需新类型；保留hits原文中文/符号，控制符净化。read_file已有m_readContent分区不变。
- Store sameBlock已包含copyText；受既有detail预算；无新增持久化。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFToolExecutor.exe`（扩展search/list content断言+新增safeInput扩展测试） | **20 tests / 309 asserts PASS**（上批19/295；+1/+14） |
| `qa_CLFViewRenderer.exe`（新增明文search/list详情测试） | **17 tests / 318 asserts PASS**（上批16/295；+1/+23） |
| `qa_CLFUiProjector.exe` | 17 tests/491 asserts PASS无回归 |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，34.73s** exit0（本机该次耗时高但全过） |
| `CLFCode.exe --version` | v0.13.1 exit0 |

断言摘要：
- ToolExecutor：search成功content原文明文等于`a:1: needle\n...`且stats正确；list成功content含`[DIR]/[FILE]/中文`；空清单known空；原result字符串不变。扩展input：search三字段精确、read path/offset/limit、list path:src、echo message保留换行、web POST带Authorization/body→仅`POST https://…\n（headers/body 不在详情中显示）`无SECRET、unknown/todo→空。
- Renderer search：compact不含`needle one`只标题统计；detailed出现`a.cpp:1: needle one`与`b.cpp:2: needle \x1B[31mred`可见转义、无raw ESC/无`RAWJSON_MUST_NOT_SHOW`/无`SECOND_ESCAPED`/无字面`\n`，命中tone Muted。list：compact不含目录文件，只`✓ list_directory src · 2 项`；detailed含`[DIR]  sub`/`[FILE] 中文名.cpp`真实多行，无raw JSON/无转义`\n`。

## 三、真实rich CUA smoke45→46（开发者非正式）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。真实模型只调用一次search_content(pattern CLFActivityHub,directory src/CLFView,fileTypes .cpp)，最终只答searched。
- **修复前smoke45** Ctrl+O：输入范围三行正确出现，但随后整段raw JSON单行自动折行、含转义\\n及stats尾部，噪声极大；保留截图`before-ctrl-o-raw-json-noise.png`。
- **修复后smoke46**：默认只见 `[OK] search_content CLFActivityHub · 18 处命中 · 1 个文件`+searched（无范围/命中原文/raw JSON）。Ctrl+O并上滚同屏实际见标题、`输入: pattern: CLFActivityHub`/续行`directory: src/CLFView`/`fileTypes: .cpp`、然后18行逐行明文真实命中如`CLFActivityHub.cpp:1: // CLFActivityHub.cpp — 只读活动源聚合实现（设计 v1.2 §13.5）`等，无JSON转义/尾部统计噪声；`/exit`正常、窗口F4关、进程0。证据 `testCLFCode/ui_test/results/rich-search-detail-readable-smoke-20261216/`（README+3png含失败前）。

## 四、边界
- 真机本轮只search范围三字段；list_directory明文只能自动（没有同批真机截图）；read/list/echo/web扩展safeInput只自动；execute_command完整输入已有真机smoke44。web headers/body永不显示，只提示存在隐藏字段。
- safeInput是明示详细审计的模型参数文本；默认compact不显示全文、不加标题第二份。search/list详情仍未语法高亮/Markdown；read_file/execute_command/web已有分区、other工具未结构化；raw旧事件/缺typed facts仍回退原文。
- 无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
