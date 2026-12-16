# UI 界面信息显示优化 — V1-B execute_command 事实与正式摘要验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `160e663`（V0/V1-A/V1-B 前几批已入库）
- **依据**：设计 v1.2 §3.2/§13.1（execute_command：stdout/stderr 分开事实、非空行计数 CRLF/CR 归一去空行、成功≤2 行内联/>2 仅摘要/空输出“无输出”、失败优先 stderr 最多3行、白名单 exit1 Success 标“退出 1（正常结果）”、超时/取消无退出码）；测试 v1.0 UI-VIEW-06/07/16 部分 oracle
- **状态**：**execute_command 专属事实 + Projector 命令正式摘要第一版已实现并通过新增自动化；仅覆盖 execute_command，非 V1 阶段验收，界面输出未变。** 其他工具 stats/Diff/warnings/safeInput 等未完成，不写成 PASS。

## 一、实现

### 1. 领域事实扩展（`CLFToolOutcomeMeta` 末尾追加）
- `std::string m_stdout; std::string m_stderr;`：原始 stdout/stderr 分开保存（详情/内联选择由 projector 决定）。
- `int m_stdoutLineCount=-1; int m_stderrLineCount=-1;`：非空行数；-1=未知（字段不存在不造 0）。

### 2. `CLFToolExecutor` 解析 `execute_command` 结果
- `buildHandlerOutcomeMeta(..., toolName)`：仅 `toolName=="execute_command"` 且结果 JSON 为对象时：
  - `stdout` 为字符串 → 存 `m_stdout`，`m_stdoutLineCount = countNonEmptyTextLines(stdout)`；
  - `stderr` 同理。
- 行数口径 `countNonEmptyTextLines`：CRLF 与孤立 CR 与 LF 都视为换行；只计非空行（空行/尾随空行不计）。与 projector 的原始行拆取实现对齐（都用同一规则过滤空行）。
- 既有 outcome/failureKind/duration/exitCode/invocation 逻辑不变；非 execute_command 工具不填这些字段（保持 -1/空），CUA 不填。

### 3. `CLFUiProjector` execute_command 正式摘要（仅 typed outcome 且命令事实可得）
- **标题后缀**：
  - Success 且有退出码：` · 退出 N`；`N==1` 时固定 ` · 退出 1（正常结果）`（绝不为 ✓ 白名单结果加 ✗）。
  - Success 且 stdout 行数=0 → ` · 无输出`；>0 → ` · N 行`。
  - Failure + ProcessExit + 有退出码 → ` · 退出 N`。
  - 超时/取消等无 `m_processExitCode` → 标题不出现“退出 N”。
- **成功内联**：仅当 `m_stdoutLineCount>=0 && <=2` 时，取非空 stdout 行最多2行作为 Normal tone 数据行（原始控制字节经 `CLFViewText::sanitizeUntrusted` 净化）；行数>2 或未知不内联正文，只留摘要。
- **失败诊断**：先取非空 stderr 行，若无非空行则取 stdout 非空行，最多3行，Error tone，逐行净化；若命令事实可得则不再重复输出 `m_reason` 原始文本，也不混入 legacy displayError。
- 其他工具 typed 分支沿用上一批：typed warnings→typed reason→legacy warningText fallback；CUA captured 提示等不变。
- 无 typed outcome 的旧事件仍走上一批过渡 fallback（标题/legacy 诊断行为不变）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 投影器（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 10 tests / 378 asserts**，exit 0（原 9/329） |
| ToolExecutor（扩写） | `.\bin\Debug\qa_CLFToolExecutor.exe` | **PASS — 15 tests / 145 asserts**，exit 0（原 15/129） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **77/77 passed，25.91s**（本次运行），exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增断言：
- `qa_CLFUiProjector` 新用例：exit0 + 3 行 stdout → ✓/退出0/3行、不内联；≤2 非空行（CRLF/空行）→内联 Normal；空 stdout→“无输出”；白名单 exit1 Success→“退出 1（正常结果）”、无 ✗、内联1行；失败 exit3→优先 stderr 前3行（跳过空行/丢弃第4行）、Error tone、不混 stdout、不重复 m_reason；stderr 无非空行→取 stdout；Timeout→无“退出 N”、诊断 timed out；Cancelled→⏹、无退出码、不内联；内联行 ESC 注入→`\x1B` 可见转义无原始 ESC。
- `qa_CLFToolExecutor` UI-FACTS 扩写：exit0 存 stdout/stderr 与原行数；CRLF+空行+尾随空行夹具 stdoutLineCount=3、stderrLineCount=2、原文保留；exit3 失败存 stdout/stderr 计数与文本；timeout 缺 stdout 字段保持 -1（未知不造0）且 stderrLineCount=1；原有成功/白名单 exit1/取消/异常/fallback 断言仍全过。

## 三、未做 / 偏差（不宣称）

- 仅完成 **execute_command** 的专属事实与摘要：read_file（实际范围/返回行数/总行数/大小/truncated）、search_content（匹配行/文件/完整性）、list_directory（entryCount/truncated）、web_fetch（HTTP 状态/最终URL/标题/正文大小）均未填充；`m_factsComplete` 仍恒 false。
- execute_command 标题尚无耗时文本（`m_durationMs` 已采集但未格式化显示）、无 stderr 详情分区/`Ctrl+O` 详情/256KiB 上限；这些属于后续详情与 renderer 批次。
- typed warnings 后端尚未填（当前仍 legacy warningText fallback）；`m_safeInput`、write diff facts、m_operation/m_path 未填；CUA 详情禁显/真实 Manager 验证未做。
- 无 read/search 内联/折叠、无 DiffCard 24-12-6-60、无详情/verbose、无 Activity/通知。
- **未接 Repl/renderer，界面输出无变化**；UI-VIEW-06/07/16 仅覆盖上述子集，不把整条/阶段记为正式 PASS；90 项未整体回填；无人工 M 项。

## 四、下一步

补齐其余工具统计/Diff facts/typed warnings/safeInput（或先接 V1-C Renderer 让已有 typed outcome/命令摘要真正可见）；继续按设计分期，不宣称未执行项。
