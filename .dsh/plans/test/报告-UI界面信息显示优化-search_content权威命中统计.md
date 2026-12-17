# UI 界面信息显示优化 — V1-B search_content 后端权威命中行/文件统计与摘要

- **日期**：2026-12-16（Round64）
- **基线**：v0.13.1；`7ecf958`（Round63盘点；代码基线`6af5362`）
- **依据**：§13.1 search_content `matchedLineCount`（匹配行去重口径由后端统一）、`matchedFileCount`、`countsComplete`；截断且不完整显示 ≥N/部分结果，不当全量；零命中合法Success→0处命中；未知不造。

## 一、生产改动
- `CLFTools/CLFSearchContent.hpp/.cpp`：
  - 新 `CLFSearchResultStats{m_valid,m_matchedLineCount,m_matchedFileCount,m_countsComplete,m_truncated,m_interrupted}`。
  - `searchContent(...)`末尾追加可选 `CLFSearchResultStats* stats=nullptr`（既有调用兼容）；内部递归搜索新增去重集合 `matchedFiles`：只有通过UTF8校验并实际计数为命中的行才insert相对path；resultCount仍原口径（含head/tail折叠掉的中间行）。
  - 有效扫描结束填stats：valid=true；lineCount=resultCount；fileCount=matchedFiles.size；truncated=resultCount>=500；interrupted；**countsComplete=!interrupted && resultCount<500 && skippedLarge.empty()**。空pattern/目录非法提前返回保持valid=false。
  - 匹配算法/忽略目录/fileTypes/输出格式/head-tail/500阈值均未改。
- `CLFTools/CLFSearchToolHandler.cpp`：有效stats时在结果JSON追加 `matchedLineCount/matchedFileCount/countsComplete`。**这是additive但模型可见JSON也新增字段**（此前list_directory等不改模型JSON；本轮如实说明）；content/已有字段语义不变，无匹配语义变化。校验失败无有效stats不写，不造0。
- `CLFTypes/CLFToolFacts.hpp` OutcomeMeta追加 `m_searchMatchedLineCount=-1/m_searchMatchedFileCount=-1/m_searchCountsComplete=false`。
- `CLFCore/CLFToolExecutor.cpp` `enrichSearchContentFacts`：仅成功toolOk，解析handler结构化字段（不从content猜），两整数字段存在且≥0才填；countsComplete仅JSON boolean true才true；缺字段/旧handler/失败/非法不造。
- `CLFView/CLFUiProjector.cpp` title摘要（Success+两统计≥0）：
  - countsComplete true：`· N 处命中`；N>0再 `· M 个文件`；N=0只`· 0 处命中`。
  - countsComplete false：N>0→`· ≥N 处命中 · ≥M 个文件 · 部分结果`；N=0→`· 部分结果`（不把下界0冒充精确0）；未知/缺字段省略。
  - 目录content仍原结果通道；rich compact只摘要，不新增刷屏。

## 二、自动验证
环境VS18 Debug v0.13.1。
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| SearchContent（扩写）`qa_CLFSearchContent.exe` | **4 tests / 327 asserts PASS**；Round65补边界断言后 **5 tests / 336 asserts PASS** |
| ToolExecutor（扩写）`qa_CLFToolExecutor.exe` | **17 tests / 249 asserts PASS**（Round62 16/228；+1/+21） |
| Projector（扩写）`qa_CLFUiProjector.exe` | **17 tests / 491 asserts PASS**（16/477；+1/+14） |
| PluginDomains（D4扩写）`qa_CLFPluginDomains.exe` | **9 tests / 52 asserts PASS**（真实插件handler输出stats） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.84s** exit0 |
| `--version` | v0.13.1 exit0 |

断言摘要：
- SearchContent：a2+b3+sub/c4→9命中/3文件完整；zero matches→0/0完整；fileTypes `.txt`仍9/3；取消回调立即true→valid/interrupted、complete=false、lower bound0（不当完整0）；空pattern→valid=false。既有head-tail 500输出测试仍过。
- PluginDomains D4真实search_content往返：parsed matchedLineCount1/matchedFileCount1/countsComplete=true；content仍含needle。
- ToolExecutor：结构化3/2 complete true→meta3/2/true且handler结果字符串完全原样；500/12 complete false→meta500/12/false；旧handler缺字段/只给行数/失败JSON→-1/-1/false不造。
- Projector：9/3完整→`✓ search_content needle src · 9 处命中 · 3 个文件`；500/12不完整→`≥500 处命中 · ≥12 个文件 · 部分结果`；0/0完整→`0 处命中`；0/0不完整→仅`部分结果`；未知→无统计。lines仍空不吐raw。

## 三、真实rich CUA smoke36（开发者非正式）
- 默认本地配置rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；v0.13.1本轮新二进制；无临时配置。
- PowerShell旁证 `Select-String -Path src/CLFView/* -SimpleMatch CLFActivityHub`：25命中行、2文件（CLFActivityHub.cpp 18、CLFActivityHub.hpp 7）。
- CUA真实模型只调用一次 `search_content(pattern=CLFActivityHub,directory=src/CLFView)`、不传fileTypes→rich工具卡实际 **`[OK] search_content CLFActivityHub · 25 处命中 · 2 个文件`**；模型最终答`matched-lines: 25, files: 2`。与独立统计一致；rich compact不刷命中原文；`/exit`正常回PowerShell/窗口关/进程0。证据 `testCLFCode/ui_test/results/rich-search-facts-smoke-20261216/`（README+1png）。

## 四、边界/剩余
- 真机只完整低命中普通txt/cpp混合文件；≥N/部分结果、零命中、中断、跳过大文件仅自动。Round65已补自动：恰好500行→stats line500/file1/truncated=true/countsComplete=false；300行虽渲染省略中间仍完整精确300/1；临时目录2行小文件+1MiB+大文件→输出“跳过1个大文件”、stats line2/file1/interrupted=false/truncated=false但countsComplete=false（只下界）。真机未制造500截断/超大文件。
- `matchedLineCount`口径=通过现有UTF8校验并计入resultCount的命中行累计（含中间折叠），不是重新定义匹配；`matchedFileCount`是这些命中行的去重相对文件数。handler JSON新增字段模型可见(additive)，与早期不改模型JSON的facts不同，未回传/不写会话额外数据。
- 其它 V1 缺口仍在：完整DiffCard/锚定/专用复制/plain、typed warnings/safeInput/m_factsComplete、web_fetch更多字段/失败边界、其它工具stats；V2若干boundary仍同Round63。无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
