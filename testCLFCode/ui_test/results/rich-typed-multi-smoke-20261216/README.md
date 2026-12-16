# 两个真实并发 subagent → 多条 typed 通知按完成顺序、不重复（Round52 smoke31）

- **性质**：开发者 CUA 冒烟，非正式 UI-M。
- **构建**：v0.13.1 `7b16113` 代码二进制（当前文档HEAD`8ff3cca`；本轮无代码改动）。
- **环境**：默认rich/NO_COLOR/color off/verbose off；local deepseek-flash；会话 `/subagent off` 关闭自动唤醒；Windows Terminal `CLFCode UI smoke31 multityped`；无临时config。

## 实际过程（两对真实子代理）
### 第一对：先慢后快
- 先派发 subagent `slowfirst`：真实 execute_command PowerShell Sleep25→FIRST_SLOW_DONE；父回waiting-one。
- 再派发 `quicksecond`：Sleep2→SECOND_QUICK_DONE；父回waiting-two。
- `quicksecond-then-slowfirst-notices.png`：屏幕先后两个独立 typed结果块：`[OK] 子任务结果 · quicksecond · 完成 · 4s · 8170 tok`（含4条正文）→ `[OK] 子任务结果 · slowfirst · 完成 · 26s · 8157 tok`（含正文）。后派发的先完成先显示；autoWake off，无父新合成答复；无 legacy `⤷`重复。

### 第二对：明确观测到2 active→1→0与完成顺序（主证据）
- `/subagent off` 仍关闭（起始已显示`子任务自动唤醒：关`）。
- 先派发 `longone`: Sleep30→LONG_ONE_DONE；父回waiting-long；ActivityBar `⚡ 子代理 1`。
- 其仍运行时派发 `shorttwo`: Sleep12→SHORT_TWO_DONE；父回waiting-short。
- `two-active-before-completions.png`：屏幕同时有 waiting-long/waiting-short，父模型思考文本也提及 max2 concurrent longone still running；底部实际 **`⚡ 子代理 2  F2 查看`**。证明两真实任务重叠active（不是顺序完成）。
- `after-longone-one-active.png`：longone先完成，屏幕出现 typed `[OK] 子任务结果 · longone · 完成 · 33s · 8166 tok` 及4行正文（含 LONG_ONE_DONE）；底部 **`⚡ 子代理 1  F2 查看`**，shorttwo尚未完成。
- `both-typed-notices-completion-order.png`：随后 shorttwo完成，出现第二个 typed `[OK] 子任务结果 · shorttwo · 完成 · 28s · 8175 tok` 及正文（含 SHORT_TWO_DONE）；底部ActivityBar已消失（0 active）。屏幕typed块实际顺序 **longone → shorttwo**，按完成顺序；两者无legacy `⤷`重复、无内容串到另一块。autoWake off所以父仍分别waiting-long/waiting-short，没有新增父合成答复。
- `/exit`正常保存退出回PowerShell、窗口关闭；`CLFCode`进程0；无临时文件需要清理。

## 边界
- 实机只默认maxActive2、两条并发Completed、autoWake off、NO_COLOR；未真机>2 active/8行溢出、Failed/Cancelled并发、autoWake on两条合成回合顺序、重试重复终态、resume重放、tap压力/cap。
- shorttwo请求Sleep12但报告实际任务耗时28s：Manager duration是真实登记→终态耗时（含模型/工具/调度开销），不等同Sleep秒数；未据此判断内部延迟原因。
- 第一对只存最终两块截图；明确2active观测来自第二对。无代码改动，沿用Round49全量ctest84/84 11.66s、v0.13.1；非阶段验收。
