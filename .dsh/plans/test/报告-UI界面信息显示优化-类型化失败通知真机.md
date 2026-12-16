# UI 界面信息显示优化 — 真实 Failed subagent 的 typed 失败通知真机（NO_COLOR + color-on红）

- **日期**：2026-12-16（Round51）
- **基线**：v0.13.1；`046d285`（仅文档在`7b16113`代码之上；本轮无代码改动）
- **依据**：已批准 §13.6 `✗ 子任务结果…失败` 类型化块、诊断/耗时、Error tone、autoWake on通知；补 Round50遗留“Failed红色仅自动未真机”。
- **结论**：**真实子代理按提示返回零字符空回答→Manager既有规则判Failed“子任务未产生最终回答”→类型化tap→rich独立失败块。NO_COLOR真机 `[FAIL] 子任务结果 · emptyreply · 失败 · 1s`；color-on真机红色 `✗ 子任务结果 · emptyreply · 失败 · 1s` +灰色诊断正文 `子任务未产生最终回答`；均无legacy `⤷`重复行，autoWake父模型收到通知后解释。** 至此 typed通知 Completed/Cancelled/Failed 三种终态均有真实真机显示证据（各自范围见下）。

## 一、真实触发与执行
- smoke29默认本地配置rich/NO_COLOR/color off/verbose off；local deepseek-flash；无临时配置。CUA请求父代理 `subagent name=emptyreply`，给子代理的唯一任务：不调用任何工具，最终回答必须零个字符空字符串。父派发后waiting。子代理真实返回空回答（不调用工具）→既有Manager `outcome.m_text.empty()` → `finalStatus=Failed` / diagnostic `子任务未产生最终回答`。
- 屏幕实际新增失败typed块（`testCLFCode/ui_test/results/rich-typed-fail-smoke-20261216/failed-typed-notice-nocolor.png`）：
  ```
  [FAIL] 子任务结果 · emptyreply · 失败 · 1s
    子任务未产生最终回答
  ```
  下方为父模型autoWake合成回合自然语言说明“已结束，状态为failed…”。**没有 legacy `⤷ 子任务 … 失败` 行**；`/exit`正常，窗口关。
- smoke30临时 `%TEMP%`配置副本仅 `ui.color="always"`，临时脚本移除NO_COLOR后 `--config temp`；日志 `render_mode=rich color=on activity_bar=on verbose=off`，temp/script即删。同版本重建二进制，重复同一真实空回答任务→再次Failed（非fake事件）。`failed-typed-notice-color-on.png`实际屏幕：
  ```
  ✗ 子任务结果 · emptyreply · 失败 · 1s
    子任务未产生最终回答
  ```
  `✗`与标题文字**红色Error**；诊断正文**灰色Muted**（不再继承标题红，延续Round49修复）。父模型收到失败通知后autoWake合成回合解释。无legacy重复行；`/exit`正常，temp已删；CLFCode进程0。
- 证据目录README+2png：`testCLFCode/ui_test/results/rich-typed-fail-smoke-20261216/`。

## 二、自动/最终验证基线
- 本轮无代码改动、无新自动target；同一 `7b16113` 代码树（当前文档HEAD`046d285`+本轮doc）Round49实跑：全量 `ctest --test-dir build -C Debug --output-on-failure -j6` **84/84 passed，11.66s**、build exit0、v0.13.1；Renderer10/180（OK/Failed/Cancelled标题/tone/ASCII/正文Muted）、Store13/249（noticeId幂等）、SubagentActivity5/123（tap队列独立/取消入队）继续有效。
- 自动仍覆盖Failed：`✗ 子任务结果 · badjob · 失败 · 5s`（失败不显示tokens）、诊断正文、Error tone、ASCII `[FAIL]`。真机补上实际Manager判Failed→tap→rich显示。

## 三、typed通知三种终态的真机覆盖现状
| 终态 | 真机 | 证据/限制 |
|---|---|---|
| Completed | 是 | Round48 NO_COLOR autoWake on/off；Round49 color-on标题绿/正文灰、autoWake off下一次输入交付；Round50 Cancelled另见 |
| Cancelled | 是 | Round50 color-on `/subagent kill id`→Warning黄`⏹…已取消·29s`+Muted`已取消(kill)`，无自动新答复 |
| Failed | 是（Round51） | 当前真实空回答→Failed：NO_COLOR `[FAIL]`与color-on红色`✗`；诊断灰；autoWake on父模型解释 |

## 四、边界/未完成
- Failed真机只覆盖“空最终回答→子任务未产生最终回答”路径；Provider错误/超时/spawn失败等其它Failed原因仍自动/未真机。父模型自然语言措辞（例如称“任务完成”或要求成功）是模型输出，不是宿主状态；宿主块明确红色✗失败，不将模型话当PASS。
- 真机单条通知；并发多通知顺序、同终态重复/重试、resume只重放一次、tap无限cap压力仍缺真机。颜色目视截图非像素数值断言；跨终端glyph未测。
- V1完整DiffCard阈值/hunk折叠/专用复制/滚动锚定、plain新renderer、其他工具facts仍未做；正式90项整体回填/人工UI-M/golden仍未做。整体目标未完成。

## 五、下一步
补并发/重试/resume等可能边界或最终诚实清点；不声称全目标/阶段complete。
