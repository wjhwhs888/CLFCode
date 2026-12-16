# UI 界面信息显示优化 — 两真实并发 subagent 的类型化通知顺序/去重真机（Round52）

- **日期**：2026-12-16（Round52）
- **基线**：v0.13.1；`8ff3cca` 文档HEAD / `7b16113`代码二进制，本轮无代码改动。
- **依据**：§13.6 多completion各自独立通知恰一次；补 Round51“并发多通知顺序未真机”。
- **结论**：**默认maxActive2 下真实两个subagent重叠运行，屏幕实际观测ActivityBar `子代理2`→`子代理1`→消失；各自独立typed块按实际完成顺序出现（longone→shorttwo），无legacy双行、无串块/重复。另第一对先派慢后派快，快任务先完成先显示（quicksecond→slowfirst）。**

## 一、真机 smoke31（默认rich/NO_COLOR，autoWake先`/subagent off`）
### 第一对（先慢后快）
- `slowfirst` Sleep25→FIRST_SLOW_DONE 先派发；`quicksecond` Sleep2→SECOND_QUICK_DONE 后派发；父分别waiting-one/waiting-two。
- `quicksecond-then-slowfirst-notices.png`：实际两块 `[OK] 子任务结果 · quicksecond · 完成 · 4s · 8170 tok` +正文；`[OK] 子任务结果 · slowfirst · 完成 · 26s · 8157 tok` +正文。先完成后显示；autoWake off无父新答复；无legacy `⤷`重复。该对未保存2active同时截图。

### 第二对（明确2→1→0证据）
- 父先派 `longone` Sleep30→LONG_ONE_DONE，回waiting-long，ActivityBar 子代理1；仍active时再派 `shorttwo` Sleep12→SHORT_TWO_DONE，回waiting-short。
- **`two-active-before-completions.png`**：屏幕两条waiting都在，父思考文本提及max2 concurrent，底部实际 `⚡ 子代理 2  F2 查看` → 两真实任务重叠active。
- **`after-longone-one-active.png`**：typed块 `[OK] 子任务结果 · longone · 完成 · 33s · 8166 tok` +4行正文含LONG_ONE_DONE；底部 `⚡ 子代理 1  F2 查看`（shorttwo仍active）。
- **`both-typed-notices-completion-order.png`**：随后出现 `[OK] 子任务结果 · shorttwo · 完成 · 28s · 8175 tok` +正文含SHORT_TWO_DONE；底部ActivityBar消失。屏幕顺序真实为 **longone → shorttwo**（按完成）；各块正文/耗时/tokens不串；无legacy `⤷`重复；autoWake off父仍waiting-long/waiting-short，无新合成答复。
- `/exit`正常回PowerShell；进程0；无临时config/脚本（默认本地配置）。证据 `testCLFCode/ui_test/results/rich-typed-multi-smoke-20261216/`（README+4png）。

## 二、解释与验证
- 两真实subagent同时active期间计数真实2，先完成者从2减至1且对应typed已显示，后完成者显示后归0；Completion记录从Manager终态独立tap按drain入队顺序呈现在rich transcript，未见重复/串块。符合§13.6每终态一独立结果块、完成顺序通知；不要求与活动条同帧原子。
- 本轮仅真实证据/文档，无代码改动。同 `7b16113` 代码树Round49全量ctest **84/84 passed，11.66s**、v0.13.1继续有效；Renderer10/180、Store13/249、SubagentActivity5/123既有自动覆盖不变。

## 三、边界/未完成
- 真机仅默认maxActive2、两条Completed并发、autoWake off、NO_COLOR；未真机>2 active/8行溢出（纯Panel测试曾覆盖10项8行溢出但非真机源）、Failed/Cancelled并发、autoWake on两条合成回合顺序、自动重试/同终态重复、resume重放/重连清除、tap无限cap压力。既有自动幂等/独立队列测试仍有效但非并发压力。
- `shorttwo`请求Sleep12但实际任务duration28s：duration为登记→终态真实值（含模型/工具/调度开销），不从Sleep数值推断延迟原因；未测Provider是否部分串行子请求，重叠结论仅来自ActivityBar真实2 active及完成顺序。
- 无正式UI-M/golden/90项整体回填；V1完整DiffCard/复制锚定等仍缺；整体目标未完成。

## 四、下一步
剩余轮次做诚实最终盘点/补必要边界；不将部分完成或开发者真机写成阶段PASS。
