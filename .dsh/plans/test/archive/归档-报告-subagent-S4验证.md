# subagent S4「Repl 唤醒与通知注入核心」验证报告（部分完成）

- **日期**：2026-12-16；**实现提交**：`d795cea`（基于 `ec35f77`）
- **状态**：S4 **核心自动唤醒/注入路径已实现并单测通过**；非完整 S4 阶段验收（S4b、`/subagent` 命令/四形态、确认栏激活/ESC/异常重试 e2e、真实 FTXUI+CUA 尚未完成）。

## 实现
- 新 `CLFCore/CLFSubagentNoticeQueue.hpp`：pending/deferred/inflight/retry≤2→drop/clear 纯状态（mutex）；`beginTurn(includeDeferred)`；deferred 不参与自动唤醒仅随普通输入。
- `CLFRepl`：构造尾参 `CLFSubagentManager* subagents=nullptr`（main 已传）；成员队列/latch。
  - run：busyChecker 加 `m_subagents->activeCount()>0`；`setWakeCallback`→latch+PostEvent Custom；`setOnIdle`/50ms timer 复用 `hasBackgroundWakeWork()`（现也看子任务 pending/completions/latch）；Loop 后先清 wakeCallback→join→cancelAllAndJoin("exit")→清队列。
  - `pollSubagentWake(asyncSubmit)`（public，qa 可驱动）：idle 防御；`takeCompletions`→`makeSubagentNotice`→pending；输出摘要行（完成 `⤷ 子任务 name 完成（Ns · tok）`/失败首行/取消；autoWake off 追加“结果将在下次输入时提供”）；autoWake on 且 pending 则 `beginTurn(false)`→`asyncSubmit.launch(submitSubagentTurn)` 合成回合。
  - `submitSubagentTurn`：仅无活动文件时 beginTurnSession("子任务通知")（有文件不重置 todo）；runTurnEx；按 `m_inputCommitted` completeTurn(true/false)，重试超限 warn；异常 requeue；不写普通输入回显/不触碰 m_lastSubmittedInput。
  - 普通 `submit` AI 路径：`turnInput.m_notices = m_subNotices.beginTurn(true)`（pending+deferred），outcome 后 completeTurn；异常 completeTurn(false)。`/clear` `/exit` 分支额外清子任务队列；背景 B 行为保持不变。
- `CLFInputHandler`：Event::Custom && idle && 非 confirm 时先 pollBackgroundWake 再 `pollSubagentWake`。
- 测试：扩 `qa_CLFReplBackground`（复用 mock HTTP/MockOutput/临时 history）新增 3 用例，共 **8 tests / 126 asserts** 全过。

## 实测
- 全量 `cmake --build build --config Debug -j6` exit0；ctest **67/67 passed，11.66s**；`--version` v0.11.0 exit0；原 B 后台 shell 5 个 BR 用例仍全绿。
- S4-1 autoWake=true：完成→poll 返回 true→合成回合 HTTP1 次→最终回答；out 含“子任务 reader 完成”；context 非系统= subagent-notice（taskId/带 [系统通知] 和子结果）+ assistant，无空 user；再次 poll 不重复。
- S4-2 autoWake=false：poll 返回 false、HTTP0、out 显示子任务摘要+“结果将在下次输入时提供”；普通 submit 后 HTTP1，context=notice + user 文本 + assistant（notice 在前）。
- S4-3 queue：deferred 不被 beginTurn(false) 取走；用户 beginTurn(true) 合并 pending+deferred；uncommitted requeue 两次后 drop；clear 清全部；retry 重置。

## 尚未完成（不宣称）
- **未执行真实 FTXUI/CUA 界面实测**：本批仅 headless Repl 单测；用户要求界面核验用 CUA+local 配置，待 S4 完整接线后做。
- S4 剩余：`/subagent [on|off|kill <id|all>]`、`/clear` `/resume` `/exit` 的 manager cancel/reconcile（S6）、确认栏激活时延后处理 e2e、F12/ESC 合成期重投 e2e、busy Enter 状态提示、待办面板/流式交错实机、S4b 无头 `--prompt --record` drain（L2 A01-A08 仍不能跑）。
- S5 持久化 launch/finish/reconcile、S6 命令级联、S7 配置/系统提示词仍未做；`reconcileSession` 仍 stub；不宣称 S4 完整验收通过。
