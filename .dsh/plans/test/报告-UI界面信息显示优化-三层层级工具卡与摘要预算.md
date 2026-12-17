# UI 界面信息显示优化 — 用户确认样式的第一阶段：主命令 / 绿色结果行 / 浅色摘要预览

> **后续变更（2026-12-17）**：用户明确“默认显示改为4行，8行太长了”，并将diff还原为原先带行号预览。本报告8行与后续无行号阶段仅作历史证据；当前行为以 `报告-UI界面信息显示优化-用户三项修订与输入框软换行.md` 为准。

- **日期**：2026-12-17；v0.13.1；基线`c4fe8f9`；用户确认 `.dsh/plans/test/screen/预期显示样式与格式.png` 为参考并接受建议：“没错，接受你的建议，核心就是主命令，下面是对号那个干啥（应该就是现在显示的绿色行），加下面浅色摘要部分显示”。
- **Goal**：用户明确继续后edit max140→160 rev15/objective更新→resume rev16 active roundsStarted140；整体目标未完成不标complete。
- **设计记录**：`.dsh/plans/design/设计-主显示三层层级与摘要预算补充.md` 状态已批准（依据用户直接确认）。保留安全净化/outcome/预算/Ctrl+O冻结语义，只更新工具卡呈现与默认摘要预算。

## 一、生产改动
- `CLFView/CLFViewTypes.hpp` CLFViewBlock追加：
  - `std::string m_actionText`：主命令/动作行，空=旧块原单行m_title。
  - `int m_summaryHiddenLines=0`：默认浅色摘要因预算省略行数。
  - `CLFUiLimits::kCompactCommandPreviewLines=8`（新呈现预算）；旧`kCompactCommandInlineLines=2`保留兼容，不再决定默认预览。
- `CLFView/CLFUiProjector.cpp`：
  - ToolStarted/Finished填 `m_actionText="⚙ "+安全注册名+安全target`；旧m_title终态行保留文案用作第二层，running时Renderer不重复m_title。
  - execute_command成功stdout>0时，默认预览最多8个非空行（净化）作为Muted浅色摘要；超出数量写`m_summaryHiddenLines`；失败仍stderr优先前3行Error，超出也计隐藏数。Ctrl+O/verbose详情生成不变（完整安全分区/预算），stdout≤2旧短详情去重保持，3–8行详细仍完整且Renderer按已存在文本去重不重复前8行。
- `CLFTUI/CLFViewRenderer.cpp`：
  - 有m_actionText时：先绘制动作行Normal（明亮中性）；终态再绘制m_title（Success绿/Error红/Warning等）；运行中只动作行。旧块m_actionText空保持旧单行。
  - 有m_summaryHiddenLines>0且非detailed/verbose→在摘要下追加Muted `… +N 行 · Ctrl+O 展开`；详细/verbose不显示假折叠提示。
  - ASCII图标映射 `⚙→[tool]`；成功/失败/取消等前缀原ASCII映射保留。颜色映射未改：Normal默认亮灰、Success绿、Muted bright-black深灰。
- `CLFTUI/CLFViewStore.cpp` sameBlock纳入m_actionText/m_summaryHiddenLines；终态冻结/详情预算不变。未改后端工具/模型输入/输出/安全策略/原有m_title契约。
- 范围：这轮先落地用户确认的主命令→绿色结果行→浅色摘要三层与execute_command成功默认8行预算+折叠提示；非一次性复刻参考图所有样式（例如JSON语法高亮、全部工具默认多行摘要）。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（新增第20测试+更新布局预期） | **20 tests / 394 asserts PASS**（上批19/375；+1/+19） |
| `qa_CLFUiProjector.exe`（更新预算/tone断言+9行→8+1折叠用例） | **17 tests / 497 asserts PASS**（上批491；+6） |
| `qa_CLFViewTerminalAdapter.exe`（运行只动作行/完成两层ASCII） | **8 tests / 101 asserts PASS**（上批100；+1） |
| `qa_CLFViewContract.exe` | 6/49 PASS（新常量static_assert8） |
| `qa_CLFViewStore.exe` | 13/249 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，15.49s** exit0；v0.13.1 |

关键断言：
- Renderer三层：主要命令行 `⚙ execute_command echo loop` Normal；结果行 `✓ execute_command echo loop · 退出0 ·10行` Success；`out-1…out-8`摘要Muted；`out-9`不默认铺出；`… +2 行 · Ctrl+O 展开` Muted仅compact。detailed与verbose：动作/标题各一份，完整out-1…10可见、不重复首8行、无Ctrl+O假折叠提示。
- 直接投影：read_file成功渲染动作行Normal `⚙ read_file a.txt` +原绿色Success摘要；失败动作Normal+红标题+Error两行诊断；旧无action块仍兼容。ASCII Adapter：运行中仅`[tool] read_file a.txt`一行；完成两行`[tool]…` + `[OK] read_file…`。
- Projector：stdout3/9/10等默认前8行Muted、hidden分别0/1/2；完整copyText留所有; 旧短1–2行 tone断言更新Muted；失败3行Error维持，超出可计hidden；原退出码/耗时/行数/读/搜/网页/通知等全部回归通过。

## 三、真实color-on smoke49（开发者CUA，非正式）
- 启动仅移除继承的NO_COLOR，无临时配置；默认rich/verbose off/local deepseek-flash。真实execute_command PowerShell输出LINE-1..LINE-10，结束done。
- compact截图 `rich-three-level-toolcard-smoke-20261217/color-on-main-command-green-result-muted-preview-fold.png`实际：主命令 `⚙ execute_command powershell …`（Normal白灰），下绿色`✓ execute_command … ·退出0·233ms·10行`，再Muted灰`LINE-1…LINE-8`和`… +2 行 · Ctrl+O 展开`，最后done。截图像素抽样主前景：动作(204,204,204)中性亮灰、绿色结果(19,161,14)、摘要/折叠(118,118,118)灰，证实三层色差；未用大边框/底色。
- Ctrl+O截图 `ctrl-o-full-input-all-ten-lines-no-hint.png`：完整`输入:`command、`stdout (10行):`到LINE-10、stderr空、done，无折叠提示、无首8重复；`/exit`正常回PowerShell窗口关闭，CLFCode进程0。注：过程中一次color-on启动命令引号误解析，创建的错误自建窗口已关闭；未触碰无关harness终端窗口，不影响证据；最终成功窗口自建并关闭。

## 四、边界/下一步
- 真机仅成功命令10行、color-on、输出前8+折叠+Ctrl+O；失败/运行中/ASCII/其他工具renderer仅自动。未真机所有插件工具逐项新色采样。动作行/多行超宽仍按原compact截断，完整输入/输出由详情；成功stderr未进入默认摘要预览（只stdout）；其他只读工具本轮默认仍原摘要/已有diff/search等特殊默认，不将8行预算误称全部工具。
- 后续阶段可继续：更多工具浅色摘要预览与统一预算/折叠提示、JSON/代码语法重点着色、diff整行风格贴近参考图，同时保持安全净化与用户噪声控制。历史三类非UI间歇观察保留；正式90项/golden/人工UI-M与完整DiffCard等仍未完成，不写阶段PASS或complete。
