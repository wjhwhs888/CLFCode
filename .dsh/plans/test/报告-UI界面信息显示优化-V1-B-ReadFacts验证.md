# UI 界面信息显示优化 — V1-B read_file 事实与正式摘要验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `3f6dc37`（V0/V1-A/V1-B 前几批已入库）
- **依据**：设计 v1.2 §3.2/§13.1（read_file：实际返回范围/returnedLineCount/可选 total/sizeBytes/truncated；1024 进制 <1024 B，否则一位小数 KB；未知字段省略、不输出正文）；测试 v1.0 UI-VIEW-01/02/03 部分 oracle
- **状态**：**read_file 专属事实 + Projector 正式摘要已实现并通过新增自动化；仅覆盖 read_file 文本路径，非 V1 阶段验收，界面输出未变。** 其他工具 stats/Diff/warnings/safeInput/详情等未完成，不写成 PASS。

## 一、实现

### 1. `CLFToolOutcomeMeta` 末尾追加 read_file 事实
`m_readStartLine=0`（1-based，0=无范围/未知）、`m_readEndLine=0`（含端点）、`m_readReturnedLineCount=-1`、`m_readTotalLineCount=-1`、`m_readSizeBytes=-1`、`m_readTruncated=false`。全部默认缺省=未知，不补造。

### 2. `CLFToolExecutor` 由原始 args + 返回 content 推导（不改 handler/模型可见内容）
- 新增内部 `enrichReadFileFacts(meta, argsJson, resultContent, hasImages)`，仅当 outcome=Success、非图片结果（`m_images` 非空则跳过）、结果 JSON 有 string `content` 时生效。
- 解析原始 `call.m_arguments` 的 `offset`/`limit`（非整数/缺省按 0）：
  - 实际返回行数 = 返回 `content` 的 getline 语义行数（尾随换行不额外造空行；空内容 0）；与 `CLFTextUtil::sliceLines` 的 getline 口径一致。
  - 实际起止行 = `max(offset,0)+1` 到 `start+returned-1`；returned=0 则 start/end=0（不显示范围）。
  - `totalLineCount` 仅在完整读取（offset<=0 && limit<=0）时=returned；局部读取保持 -1（未知不猜；没有改 handler 输出给模型）。
  - `truncated`：offset>0 或（已知 total 且 returned<total）；仅 limit 截断而 total 未知时不臆断。
  - `sizeBytes`：`std::filesystem::file_size(u8path(path))` 成功才写；不存在/失败保持 -1。
- **模型可见 tool result 内容逐字节保持 handler JSON 原样**（测试断言 `results[0].m_content == fullJson`，meta 仅在事件字段中）。未修改 `CLFFileOpsHandlers`/插件 DLL 输出契约。
- 其他工具不填 read 字段；CUA/图片不填 read 范围。

### 3. `CLFUiProjector` read_file 正式摘要（typed Success 且 returnedLineCount≥0）
- 标题追加实际范围 `:<start>-<end>`（仅 start>0 且 end>=start；0 行不显示 `0-0`）；追加 ` · N 行`；`sizeBytes≥0` 时追加 ` · <formatByteSize>`。
- `formatByteSize`：1024 进制；<1024 → `N B`；否则 `%.1f KB`（1200→`1.2 KB`，1024→`1.0 KB`，1023→`1023 B`）。
- 未知 size/returned 缺失时相应片段省略；returned=-1 整段不显示只留基础安全标题。
- read_file Success 仍不输出文件正文数据行（只有 typed warnings 等例外可追加）；`m_copyText` 仍为净化 summary。
- 失败仍走通用 typed reason（legacy 诊断仍只用于无 typed 旧事件）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 投影器（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 11 tests / 395 asserts**，exit 0（原 10/378） |
| ToolExecutor（扩写） | `.\bin\Debug\qa_CLFToolExecutor.exe` | **PASS — 15 tests / 175 asserts**，exit 0（原 15/145） |
| 全量回归（首跑） | `ctest --test-dir build -C Debug --output-on-failure -j6` | **76/77**：`qa_CLFAsyncTaskManager` 在 `src/test/qa_CLFAsyncTaskManager.cpp:391`（AB-10 `activeInCallback==1`）单次失败；其余 76 项通过 |
| 失败项单独复跑 | `.\bin\Debug\qa_CLFAsyncTaskManager.exe` | **PASS — 19 tests / 339 asserts**，exit 0 |
| 全量回归（复跑） | 同上 ctest 命令 | **77/77 passed，11.78s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

- **观察项（如实记录）**：本批未改 AsyncTaskManager/Async 相关代码；首跑出现的 AB-10 回调 activeCount 时序断言失败在立即单独复跑与全量复跑均未重现（历史 S0 期间也记录过 CUA 测试偶发、单跑通过的类似抖动，但 AsyncTaskManager 此项属新观察，后续全量如再触发需专项排查其线程时序假设）。本次不把该失败隐藏，也不宣称其根因已解决。
- 新增 `qa_CLFUiProjector` read_file 用例：完整读取标题精确 `✓ read_file src/a.cpp:1-20 · 20 行 · 1.2 KB` 且无正文 lines；局部实际范围 `5-8 · 4 行 · 512 B`（total 未知）；0 行 → `· 0 行 · 0 B` 无 `0-0`；size 未知省略；returned=-1 只有基础标题；1023 B→`1023 B`、1024 B→`1.0 KB`。
- 新增 `qa_CLFToolExecutor` read_file 事实用例（真实临时文件，路径经 `path.string()` 传入）：完整读 5 行→returned=5/start=1/end=5/total=5/size=30/truncated=false，且 `results[0].m_content` 与原 handler JSON 完全相同；offset=1 limit=2 返回2行→start=2/end=3/total=-1/size=30/truncated=true；offset=10 越界返回0行→start=0/end=0/returned=0/truncated=true；不存在路径→size=-1 不造；普通 read_file "data"→returned=1/start=1/end=1/total=1/truncated=false。命令事实的上一批断言全部仍过。

## 三、未做 / 偏差（不宣称）

- 仅 read_file 文本路径：search_content 匹配行/文件/完整性、list_directory entryCount/truncated、web_fetch HTTP 状态/最终 URL/标题/正文大小均未填；`m_factsComplete` 仍恒 false。
- read_file 局部读取的 totalLineCount 未知=-1；仅 limit 截断且 total 未知时 `m_readTruncated` 可能为 false（不猜）。未在 UI 显示 total/truncated 标记（当前标题只用实际范围/returned/size）。
- read_file 图片结果（m_images 非空）不填文本行 facts；图片占位/附件白名单展示尚未实现。
- 尚无 read_file 失败专项 typed errorCode/reason 语义（仍通用 ToolError+legacy reason 文本）；无详情/展开全文、256KiB 上限、DiffCard、Activity、通知类型化投影。
- **未接 Repl/renderer，界面输出无变化**；UI-VIEW-01/02/03 仅覆盖上述子集，不把整条/阶段记为正式 PASS；90 项未整体回填；无人工 M 项。

## 四、下一步

继续补齐其余工具统计（search/list/web）与写操作 Diff facts/typed warnings/safeInput；或转入 V1-C Renderer 接线。对 `qa_CLFAsyncTaskManager` AB-10 偶发在后续全量中保持观察，若复现另立根因排查。
