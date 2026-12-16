# UI 界面信息显示优化 — §13.6 类型化 subagent 完成通知 tap（真实 rich 结果块）

- **日期**：2026-12-16（Round48）
- **基线**：v0.13.1；`3862a34`（真实 progress observer 第一阶段）
- **依据**：已批准只读补充 §二/§13.6；Manager 只读 tap → 仅 UI 泵 drain → 独立 SubagentNotice 块；noticeId=taskId:终态枚举码；autoWake on/off 通知不丢；rich legacy emitContent 同通知抑制不双打。
- **结论**：**Manager 终态类型化只读队列、Repl 泵线程 drain/rich 提交、独立稳定身份 SubagentNotice 构造/Store幂等/Renderer 标签图标耗时正文已实现。真机 Completed autoWake on 显示新结果块且无 legacy 重复；autoWake off 仍显示结果块且无父模型自动新答复。** 仍非整体 V2/阶段 PASS（见边界）。

## 一、实现
### 1.1 Manager 只读 tap（不改既有行为）
- `CLFCore/CLFSubagentManager.hpp/.cpp`：新 `CLFSubagentNoticeRecord{CLFSubagentCompletion m_completion; uint64_t m_sequence;}`；`drainSubagentNotices()/hasPendingSubagentNotices()`；独立 mutex+deque（全内存，不写会话/模型上下文）。
- `onTerminal` 在构造既有 `CLFSubagentCompletion rec` 后：既有 `m_recent` 保留（push copy）；`enqueueSubagentNotice(rec)` 入 tap（含 Completed/Failed/Cancelled 所有终态；sequence 入队单调仅诊断/顺序）。入队 catch 全吞，不影响既有 finish 落盘/父 completion/wake。
- tap 与既有 `takeCompletions()` 完全独立：drain 不消费/不改变父通知与 autoWake；无 autoWake 判断；不依赖 `emitContent` 文本。既有 takeCompletions 对 Cancelled 的旧行为不改（仍只由 AutoWake/既有路径负责），新 tap 让取消也能有 typed UI 通知。

### 1.2 纯视图块构造（ClfView 只依赖 types，不 include core）
- 新 `CLFView/CLFSubagentNoticeView.hpp/.cpp`（加入 `src/CMakeLists.txt clf_view`）：`CLFSubagentNoticeInput`、`makeSubagentNoticeId(taskId,terminalCode)`、`makeSubagentNoticeBlock(input)`。
- `CLFViewBlock` 追加 `m_noticeId`；非空时 Store `keyOf` 用 `("notice", m_noticeId)`，同任务同终态重复/文案耗时变化命中同键终态冻结幂等忽略，不漂移；不同终态码不同块。`sameBlock` 比较 m_noticeId。普通块身份不变。
- 块：`kind=SubagentNotice`、status Completed→Ok/Failed→Failed/Cancelled→Cancelled；title 固定标签「子任务结果」+状态图标 ✓/✗/⏹ +净化 name + 完成/失败/已取消 + 有效耗时秒数（终态 tokens 仅 Completed≥0 显示）；正文来自 completion 已截断 m_text（空取 diagnostic；Failed额外行去重后附失败原因），经 sanitizeUntrusted 逐行；无 raw XML/legacy 文案解析；不写 m_copyText；Empty正文只有标题。
- Renderer 既有 default 直接支持：tone Ok→Success（绿）/Failed→Error（红）/Cancelled→Warning；ASCII fallback `[OK]/[FAIL]/[STOP]`；正文缩进两格按宽显示。未为通知新造角色/不混 user/assistant。

### 1.3 Adapter / Repl
- `CLFViewTerminalAdapter::appendSubagentNotice(input)`：在 adapter own mutex 下 make block → BlockClosed → store.apply（重复幂等）→ rerenderLocked；只给 rich 泵线程用。
- `CLFRepl::pollSubagentWake`（UI 主线程/Custom idle 泵）：
  - 仅当 `m_viewAdapter`（rich）先 `drainSubagentNotices()`，逐记录映射 `CLFSubagentNoticeInput`（domain status → view status；terminalCode=static_cast<int>(CLFSubagentStatus) Completed1/Failed2/Cancelled3）→ adapter追加；
  - 然后原 `takeCompletions()` + 既有 converted/pending/wake 逻辑原样；若极旧路径 batch 无对应 typed id 则用同一映射追加，防丢。
  - **rich 不再走 legacy `emitContent("⤷ 子任务…")`**（条件 m_output && !m_viewAdapter）；防同一结果双打。legacy/plain m_viewAdapter 空不 drain、输出完全原路；不误吞队列。
  - `hasBackgroundWakeWork` 增 `hasPendingSubagentNotices()` 让取消等无 completion wake 时 Custom 也能泵到；autoWake off 仍先显示 typed tap，不启动父模型合成回合。
- 不改 Model/工具/会话 schema/父 wake 队列/persist/wake回包。

## 二、自动验证
环境 VS18 Debug v0.13.1。

| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| SubagentActivity（扩写）`qa_CLFSubagentActivity.exe` | **5 tests / 123 asserts PASS**（Round47 4/100；新增tap测试 +取消tap断言） |
| Renderer（扩写）`qa_CLFViewRenderer.exe` | **10 tests / 177 asserts PASS**（原9/154；新增typed notice构造/渲染） |
| Store（扩写）`qa_CLFViewStore.exe` | **13 tests / 249 asserts PASS**（原12/233；新增noticeId幂等） |
| 回归 targets | `qa_CLFSubagentManager`14/169、`qa_CLFReplBackground`8/126、adapter8/85、UIProjector15/463、ActivityText8/76、ActivityPanel4/43、AsyncTaskManager19/339、AgentLoop49/40196 全 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，22.52s** exit0 |
| `--version` | v0.13.1 exit0 |

新增断言摘要：
- Manager tap：autoWake=false，真实 BlockingChild完成→hasPending true；drain返回1条 sequence≥1、taskId/name/status Completed/text activity-done/tokens7/duration≥0；drain后为空不重通知；既有 takeCompletions 仍返回同条（独立）。Cancelled终态（真实Manager cancel）drain 记录 status Cancelled/cancelSource test-kill，既有旧语义不改。
- Pure block/renderer：Completed input taskId sub-abc name progcheck text含两行和 ESC duration20123 tokens8175→noticeId `sub-abc:1`、kind SubagentNotice、title `✓ 子任务结果 · progcheck · 完成 · 20s · 8175 tok`、正文2行净化无ESC、tone Success、ASCII `[OK]…`；Failed→`✗ … · 失败 · 5s` 不显示 tokens、正文 diagnostic、tone Error/ASCII `[FAIL]`；Cancelled→`⏹ … · 已取消 · 3s`、tone Warning/ASCII `[STOP]`；不同终态码 noticeId 不同。
- Store：同 noticeId 重复提交即便 duration/tokens/text 改也不新增/不改 title/正文/仍rev1；不同 code 添另一块；普通 tool block身份仍正常。

## 三、真实 rich TUI CUA（smoke25，开发者非正式）
默认本地配置 rich/NO_COLOR local deepseek-flash；无临时配置。两轮真实 `subagent→execute_command powershell Sleep→总结`：
1. **autoWake on**（`typed-subagent-notice-body.png`）：真实 `typedcheck` Sleep3→TYPED_OK。结束屏幕新增独立结果块：
   `[OK] 子任务结果 · typedcheck · 完成 · 5s · 8113 tok`
   后缩进4行数字要点（结论/关键产出/未完成/父级需知），再父最终 `done`。**没有 legacy `⤷ 子任务 … 完成` 行**；正文截断来自既有 completion/宽度显示。
2. `/subagent off` 得 `子任务自动唤醒：关`；再派发 `typedoff` Sleep2→OFF_OK，父先 `waiting`。**autoWake off**（`typed-notice-autowake-off.png`）：实际显示 `[OK] 子任务结果 · typedoff · 完成 · 3s · 8248 tok` + 4行正文；之后无新父模型答复，依旧 waiting；无 legacy双行。`/exit` 正常回PowerShell；窗口已关。
- 证据 `testCLFCode/ui_test/results/rich-typed-notice-smoke-20261216/`（2png+README）。

## 四、边界/未完成
- 真机只 Completed＋autoWake on/off成功路径；Failed（✗/红/失败原因）/Cancelled（⏹/黄）仅纯 Renderer/Store/Manager自动，不声称真机；color-on typed新块着色未截图（NO_COLOR实见 ASCII [OK]/正文；tone自动）。
- 真机未发下一条用户输入验证autoWake off pending notices注入模型上下文仍为原逻辑（未改）；rich下旧 legacy “结果将在下次输入时提供”末尾提示不再渲染，typed 结果块替代；未真机测自动重试/同一终态重复通知、并发多通知顺序、resume只重放一次。
- 队列无独立大小cap（与既有 completion 队列同为内存未读保留）；大量不 drain 的内存风险/压力未测。drain/提交仅设计给 UI 泵线程，未加线程ID断言；Repl legacy/plain不drain。
- 仍无正式 UI-M/golden/阶段 PASS；V1 DiffCard/复制锚定等其余缺口仍存；整体目标未完成。

## 五、下一步
补 typed tap 的失败/取消/autoWake off 后续输入/重复/并发验证；V1完整DiffCard/复制锚定；最终正式测试清点。
