# UI 界面信息显示优化 — Ctrl+O/verbose execute_command 完整安全输入按需审计（延长后连续第六批）

- **日期**：2026-12-16；v0.13.1；基线`b814e1f`；用户重点：主显示区内容丰富度与降噪。
- **依据**：§3.2默认只短命令摘要；§3.5/§13.5 L1详细视图展示完整工具输入/输出，L2 verbose实时内联。后端`CLFToolInvocationMeta.m_safeInput`此前始终空实现。本轮填execute_command完整命令→Ctrl+O/verbose显示，默认不动不加噪。
- **结论**：execute_command非CUA元数据追加完整command（≤2KiB UTF8安全，超出明示截断）；Projector复制到块`m_inputText`并净化；Renderer仅detailed/verbose以Muted `输入:` 展示，多行续行对齐自动折行；compact忽略。真机长命令默认仍截断摘要，Ctrl+O实际看到完整命令尾部和全文换行。

## 一、生产改动
- `CLFCore/CLFToolExecutor.cpp makeInvocationMeta`（Started/Finished共用）：仅`!isCua && name=="execute_command"`时解析args.command字符串；非空时`m_safeInput=cmd`，超过2048字节用`CLFTextUtil::utf8SafeHead(cmd,2048,"\n…（输入过长已截断）")`；非法/空不造。CUA绝不填；subagent prompt不进safeInput；其他工具本轮不填。
- `CLFView/CLFViewTypes.hpp` `CLFViewBlock`追加 `std::string m_inputText`（已净化详细输入；默认空）。`CLFTUI/CLFViewStore.cpp sameBlock`纳入比较，终态/预算逻辑保持。
- `CLFView/CLFUiProjector.cpp` onToolStarted/onToolFinished：若invocation.m_detailAllowed且m_safeInput非空→`b.m_inputText=CLFViewText::sanitizeUntrusted(m_safeInput)`。默认compact字段存在但不绘制；标题/默认摘要不增加第二份命令。
- `CLFTUI/CLFViewRenderer.cpp` default分支：仅`m_detailed||m_verbose`且m_inputText非空且ToolInvocation/CommandOutput→按行先显示`  输入: <首行>`（Muted），后续行用对齐8空格前缀`        `；`appendStyled`详细模式按可用宽自动换行、保留缩进，不丢内容/不解释控制符。随后原stdout/stderr详情/todo/diff等照旧，短stdout已内联去重逻辑不变。
- 不改模型可见输出/命令内容/调度/业务。默认主显示降噪保持；只在用户主动审计层加丰富度。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFToolExecutor.exe`（扩展safeTarget/输入测试） | **19 tests / 295 asserts PASS**（上批289；+6） |
| `qa_CLFViewRenderer.exe`（新增输入详细渲染测试） | **16 tests / 295 asserts PASS**（上批15/281；+1/+14） |
| `qa_CLFViewStore.exe` | 13 tests/249 asserts PASS；UiProjector17/491 PASS无回归 |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，18.22s** exit0（本次耗时偏高但全过） |
| `CLFCode.exe --version` | v0.13.1 exit0 |

断言：ToolExecutor真实事件execute_command多行脚本`{\nWrite-Output hi\n}`→Started/Finished m_safeInput逐字等于完整命令，而safeTarget仅摘要；3000字节command→safeInput包含`输入过长已截断`且短于原文/保留开头；subagent带SECRET prompt→safeInput空。Renderer：Projector经Started/Finished保留m_inputText；compact文本不含“输入:”或尾标记TAIL_INPUT；detailed与verbose均含`输入: powershell -NoProfile -File script.ps1`、续行含可见`\\x1B[31mTAIL_INPUT`、无裸ESC；输入行tone=Muted。旧Renderer测试默认摘要无回归。

## 三、真实rich CUA smoke44（开发者非正式）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。真实请求只调用一次execute_command运行`powershell -NoProfile -Command "Start-Sleep -Milliseconds 700; Write-Output INPUT_AUDIT_OK; Write-Output SECOND_LINE"`，最终只答inspected。
- `default-concise-title-and-short-stdout.png`：默认标题保持截断摘要：`[OK] execute_command powershell -NoProfile -Command "Start-Sleep -Millise... · 退出 0 · 937ms · 2 行`；两行短stdout INPUT_AUDIT_OK/SECOND_LINE内联；没有完整`输入:`审计行/raw JSON。937ms是真机<1s毫秒格式额外实证。
- `ctrl-o-full-command-input-wrapped.png`：Ctrl+O同卡先原摘要/两行stdout，随后Muted `输入: full powershell ... SECOND_LINE"`完整命令在771列终端宽度处自动折行（尾部SECOND_LINE完整可见），再inspected；思考摘要按前批自动展开。`/exit`正常回PowerShell、窗口F4关闭、进程0。证据`testCLFCode/ui_test/results/rich-command-input-audit-smoke-20261216/`（README+2png）。

## 四、边界
- 真机完整单行长命令自动wrap+成功<1s/2行stdout；多行命令续行缩进、ESC净化、超2KiB截断标记、verbose=true默认布局仅自动；未真机多行或真正超长。
- 仅execute_command填充安全输入；环境变量/其他隐式参数不存在于命令字符串不显示；subagent prompt/CUA不泄；未改任何模型可见内容。命令敏感内容在全量命令字符串中会显示于明示审计层，属用户请求的输入审计；默认compact不显示全文。
- 无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
