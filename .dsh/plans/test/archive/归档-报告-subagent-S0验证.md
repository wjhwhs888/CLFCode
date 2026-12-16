# subagent S0「回合终态与结构化结果」自动化验证报告

- **日期**：2026-12-16
- **实现提交**：`c083c4c`（分支 `feat/subagent-s0`），合入 master `1363114`
- **依据**：`.dsh/plans/design/设计-subagent机制与实现.md` v3 §三 3.1/3.6、§四 4.4/4.5、§七 S0（已批准）；`.dsh/plans/test/测试-subagent-触发场景.md` v1.2（已批准）
- **结论**：**S0 自动化验证 PASS**（build exit0、全量 ctest **61/61 passed / 12.02s**、`--version` v0.11.0 exit0）。**不代表 S0 已获用户签认**：真实 API 实机对话回归未执行，仅做单元/集成级兼容验证；S1–S9 未开工。
- **范围**：只动 C++ core/TUI/类型与测试；未改 CUA、网络、配置、发布包、VERSION；无新真实 API 调用、未改任何 local 配置。

## 一、实现落点

| 设计条款 | 落点 | 说明 |
|---|---|---|
| §3.1 `CLFTurnInput`/`CLFTurnOutcome` | `CLFCore/CLFAgentLoop.hpp` | `Status{Completed,CapReached,Interrupted,Error}` + `m_text/m_error/m_inputCommitted` |
| §3.1 `runTurnEx` 映射 / 兼容壳 | `CLFAgentLoop.cpp` | 所有返回点改结构化；`runTurn` 保持旧返回形状（stream 完成空串、Error `"[Error] "` 前缀、Interrupted `"[Interrupted]"`） |
| §3.1 `finishTurn`/`runWrapUp` | `CLFAgentLoop.cpp` | `finishTurn` 总是返回最终全文（流式也有）；`runWrapUp` 返回 CapReached/Interrupted outcome；不再用字符串哨兵表达控制流 |
| §3.1 空文本规则 | `finishTurn` | `finalContent.empty()` 不 `addMessage("assistant","")` |
| §3.1 notices 注入 | `CLFContext::addMessage`、`prepareTurn` | 通知先于 user、带 `subtype="subagent-notice"`/`taskId`；空文本合成回合不产生空 user 消息；提交后才置 `m_turnInputCommitted=true` |
| §3.6 类型/事件追加 | `CLFTypes/CLFTypes.hpp`、`CLFTypes/CLFEvents.hpp` | `CLFSubagentNotice`；`CLFMessage` 末尾追加 `m_subtype/m_taskId`；`CLFEventType::TurnFailed` 追加为第 24 个（旧值不变）；`CLFAgentEvent` 末尾追加 `m_notices/m_origin/m_inputCommitted/m_errorText` |
| §3.6 TurnFailed | `runTurnEx` Error 路径、`emitTurnFailed`、`CLFTerminalEventAdapter` | Error 终态必发 `TurnFailed{turnId,m_errorText}`；适配器只 `stopStatusTimer()`，不重复渲染 |
| §3.6 writer 状态机 | `CLFSessionWriter.*`、`CLFMessageCodec.cpp` | TurnStarted 无条件清 `m_userInput/m_notices/m_toolEvents`；notices 先于 user 落库且 `subtype/taskId` 仅非空写；`Interrupted && !m_inputCommitted` 不写行；`TurnFailed` 按 `withAssistant=false` 写 turn 行；codec 往返保留来源字段，协议请求序列化忽略它们 |
| §4.4 `requestInterrupt` + sticky | `CLFAgentLoop.hpp/.cpp` | `requestInterrupt()` 按 sticky→即时→abort 顺序；`prepareTurn` 先清即时中断再 `exchange` sticky；预取消不发 TurnStarted/不发请求/不写上下文，返回 Interrupted 且未提交 |
| 审查 A13 打印规则 | `CLFTUI/CLFRepl.cpp/.hpp` | 新纯函数 `replTurnOutputText(outcome, stream)`：Completed/CapReached 非流式全文、流式不打印；Error 一律 `[Error] `+m_error；Interrupted 不打印；`submit` 改用 `runTurnEx` |
| 审查 A14 `setOutput(nullptr)` | `CLFAgentLoop::setOutput` | 先解绑旧 output 的 `onInterrupt`，再判空；空 output 下回合仍可完成 |
| §4.4 Interrupted 提交事实 | `emitInterrupted` | 事件 `m_inputCommitted` 取自本回合提交状态；摘要期/预取消为 false，提交后为 true |

## 二、实测命令与结果

工作目录 `E:\wjh_work\Project\ProjectClion\CLFCode`，master 合并 `1363114` 后：

```powershell
cmake --build build --config Debug -j6
ctest --test-dir build -C Debug --output-on-failure -j6
.\bin\Debug\CLFCode.exe --version
```

| 项 | 结果 |
|---|---|
| Debug 全量构建 | exit 0 |
| 全量 ctest | **61/61 passed，Total Test time 12.02s，exit 0**（新增 `qa_CLFTurnOutcome`，原 60 目标） |
| `CLFCode.exe --version` | 输出 `v0.11.0`，exit 0 |
| `qa_CLFTurnOutcome` | **11 tests / 141 asserts**，直接运行 5 次全部 exit 0 |
| `qa_CLFSessionWriter`（扩写后） | **10 tests / 115 asserts** 全过 |
| `qa_CLFMessageCodec`（扩写后） | **18 tests / 84 asserts** 全过 |
| `qa_CLFEvents`（更新计数后） | **3 tests / 35 asserts** 全过 |
| 既有 `qa_CLFAgentLoop` 等 | 全过（原 60 个测试目标全部保留在 61 个总数内） |

> 抖动记录：扩写测试后第一次并行全量时既有 `qa_CLFCuaClient` 偶发失败一次（日志无错误详情），立即单独重跑通过，随后全量 61/61 通过；未改任何 CUA 代码，记为既有测试待观察抖动。

## 三、E1–E9 / W / P8 对应

新文件 `src/test/qa_CLFTurnOutcome.cpp`（suite `CLFTurnOutcome`，11 tests）：

| 编号 | 断言要点 | 结果 |
|---|---|---|
| E1 | stream=true 完成时 `m_text` 为完整全文（跨两个 delta 拼接）、`m_inputCommitted=true`、TurnFinished.text 一致 | PASS |
| E2a | contextCompression+阈值触发第 11 回合摘要；摘要同步请求在途中父级 ESC → Interrupted、`m_inputCommitted=false`、上下文大小不变、只有摘要 HTTP 调用、Interrupted 事件 false | PASS |
| E2b | 流式提交后 ESC → Interrupted、`m_inputCommitted=true`、事件 true、无 TurnFailed | PASS |
| E3 | 非法 finish_reason → Error、m_error 非空含原因、TurnFailed 恰一条且 errorText/turnId 对齐、StatusChanged(Error) 存在 | PASS |
| E4 | maxToolCallIterations=1 触发工具→wrap-up → CapReached、m_text 为收尾全文、已提交、2 次同步请求 | PASS |
| E5 | 2 条 notices 先于 user 进上下文并带 subtype/taskId；TurnStarted.m_notices 一致；请求体含通知正文但不含 subtype/taskId/taskId 值；空文本合成回合只入 notice+assistant、无空 user | PASS |
| E6 | `runTurn` 兼容壳：stream 完成返空串；sync 返文本；错误逐字 `"[Error] Unexpected finish_reason: 'bogus'"`；sync CapReached 返全文 | PASS |
| E7 | `requestInterrupt()` 先于 `runTurnEx` → Interrupted/未提交/空文本/0 HTTP/上下文不变/0 TurnStarted/1 Interrupted(false)；下一次正常回合 Completed 且未被 sticky 误伤 | PASS |
| E8 | 空最终文本不 addMessage(assistant,"")（上下文仅 user）；接真实 writer（手动泵）落盘 turn 行 messages 仅 user、无空 assistant、无 event_log | PASS |
| E9 | `setOutput(&out)` 注册后可被 `setOutput(nullptr)` 解绑（hasCallback false）、旧回调触发安全；无 output 时回合仍 Completed | PASS |
| R1（补强） | Repl 打印纯函数：Completed/CapReached 非流式返回全文/流式空；Error 两种 stream 都 `[Error] boom`；Interrupted 与空文本都空 | PASS |

既有 `qa_CLFSessionWriter` 新增 W7–W10：

| 编号 | 断言要点 | 结果 |
|---|---|---|
| W7 | TurnStarted.m_notices 落库为前导 user 消息带 subtype/taskId；普通 user 不带；仅 notice（user/assistant 空）也写 turn 行 | PASS |
| W8 | Interrupted(inputCommitted=false) 不写 turn 行（仅 header）；后续正常回合无旧输入残留；已提交中断回归仍由既有 W6 覆盖 | PASS |
| W9 | TurnFailed：错误回合落 turn 行（notice+user，无 assistant，无 event_log） | PASS |
| W10/P8 | TurnFailed 前有 ToolFinished：turn 行含合成 assistant(tool_calls)+tool（协议闭合），event_log 1 行；下一回合只含新 user+assistant、无旧工具，且不再产生 event_log | PASS |

`qa_CLFMessageCodec` 新增 L2b：`subtype/taskId` 序列化往返、空值不写字段、无字段老文件解析为空/不报错。`qa_CLFEvents` 把协议计数 static_assert 从 23 改为 24（TurnFailed 末尾追加），E1 默认值补断言 `m_notices/m_origin/m_inputCommitted=true/m_errorText`。

## 四、未完成 / 不宣称

- 未执行真实 API 的“实机对话逐字不变”回归（无新增付费 API 调用）；只以 Mock HTTP 全路径 + `runTurn` 兼容壳断言 + Repl 纯函数测试覆盖打印规则。
- 未做用户签认；不写“S0 签收”。若用户实机发现差异，再按根因修复并回写本报告。
- 属后续批次未做：S1 Manager/fake child、S2 真子 agent 装配、S3 `TurnStarted.m_notices`/Replayer `HistoryUser.m_origin`/摘要/标题跳过 notice 等完整接线（本批只落类型/上下文/writer/codec 基础，不宣称 S3 完成）、S4 唤醒/UI、S4b 无头 drain、S5 对账、S6 命令/级联、S7 配置/提示词、S8/S9 真实验收。
