# subagent S2「真子 agent 装配」验证报告

- **日期**：2026-12-16
- **实现提交**：`dded910`（master，基于 `57ac762`）
- **依据**：`.dsh/plans/design/设计-subagent机制与实现.md` v3 §3.4、§4.2（11 条）、§4.7、§七 S2；用户“继续，需要界面核验的，使用CUA进行实际测试，model和key都早local配置”授权真实 API/后续界面实测。
- **结论**：**S2 自动化 PASS + 真实 API 只读派单 PASS**。Debug 全量构建 exit0；默认全量 ctest **66/66 passed，11.80s**；`qa_CLFSubagentS2` 默认 fake HTTP **11 tests / 126 asserts**；设置 `CLF_RUN_SUBAGENT_REAL=1` 用本机 `config/agent_settings.local.json` 实测 **152 asserts（同 11 tests）全过 exit0**。S2 验收项不含 UI 交互，本批未使用 CUA；UI 唤醒/命令属于 S4/S5，届时按用户要求用 CUA 实际测试。

## 一、实现（`dded910`）

| 文件 | 内容 |
|---|---|
| `src/CLFTools/CLFSubagentChild.hpp/.cpp`（新） | 设计 §4.2 11 条：①cfg 用 manager 已覆盖的 stream=false/contextCompression=false；②独立 `CLFAgentLoop(cfg,nullptr,{},fileService)`（可选测试 HTTP 注入）；③`registerBuiltinTools(*loop, allow?manager:nullptr)` + `registerPluginTools(*loop,*pluginManager)`；④`setSecurityMode(modeFromString(spec.m_securityMode))`；⑤confirm 回调一律 deny 并记 `[Subagent] confirm denied`；⑥不 setOutput；⑦独立 `CLFEventBus` + `CLFSessionWriter` + `loop.setEventBus`；⑧`setHistoryDir(<spec.m_historyDir>/<taskId>)`、`beginTurnSession("subagent-"+name)`，不设 todo/不 resume/不 closeSummary；⑨`run()=loop.runTurnEx({brief,{}})`；⑩成员顺序 bus→loop→writer（析构 writer→loop→bus），`requestInterrupt` 转发 sticky，`totalTokens` 读完成缓存 atomic；⑪`spec.m_visionEnabled` 为真则 `setImageInputEnabled(true)`。另提供 `makeSubagentChild(spec,mgr&,pluginManager&,fileService)` 工厂。 |
| `src/CLFTools/CLFSubagentTool.hpp/.cpp`（新） | 描述/参数 schema/`risk=Read`/恒并发安全/不 concludesTurn（按 §3.4）；handler 校验 JSON/description/prompt 非空，恒定拼 `[子代理任务]` 前缀 + 模型 prompt + 四项输出契约；调用 `manager.launch(description,brief, agent.getCurrentTurnId(),...)`；成功 `{"success":true,"content":"started subagent <name> (<id>)","taskId":"sub-…"}`，拒绝 `{"success":false,"error":…}`。 |
| `src/CLFTools/CLFBuiltinTools.*` | `registerBuiltinTools(agent, CLFSubagentManager* = nullptr)`（默认保持旧调用）；manager 非空时调用 `registerSubagentTool` 追加 `subagent`；null 不注册。 |
| `src/CLFCore/CLFSubagentManager.*` | `CLFSubagentSpec` 追加 `m_taskId`，manager 在子线程内由 `ctx.taskId()` 填入；不改 S1 其他 API。 |
| `src/CLFCore/CLFAgentLoop.hpp` | 新增 `getCurrentTurnId()`（同 worker 线程给 subagent 回执传 turnId，供 S5 launch 行）。 |
| `src/main.cpp` | 装配 `CLFSubagentManager` + `makeSubagentChild` 工厂 + 父 session/security/vision getter + `setAutoWake`；`registerBuiltinTools(agent, subagentManager.get())`（交互/非交互均注册）；manager 声明在 agent 之后（析构先 cancel/join 再释放 agent）。Repl 的 `subagent` 参数/UI 唤醒仍属 S4，本批未改 Repl。 |
| `src/CMakeLists.txt`、`src/test/CMakeLists.txt` | 编入新工具/子 agent 源；注册 `qa_CLFSubagentS2`（链 clf_core/clf_tools/OpenSSL；WIN32 ws2_32 crypt32）。 |

## 二、自动化（fake HTTP，默认 ctest 不触网）

```powershell
cmake --build build --config Debug -j6
ctest --test-dir build -C Debug --output-on-failure -j6
.\bin\Debug\CLFCode.exe --version
```

| 项 | 结果 |
|---|---|
| Debug 全量构建 | exit 0 |
| 全量 ctest（最终） | **66/66 passed，11.80s，exit 0**（S1 后 65 目标 + 新 `qa_CLFSubagentS2`） |
| `qa_CLFSubagentS2` 默认 | **11 tests / 126 asserts** 全过（exit0） |
| `--version` | `v0.11.0`，exit0 |
| 回归 | 原 65 目标全过（含 S1 `qa_CLFSubagentManager` 14/169、B/进程/插件套件） |

用例：ST-01 注册（null 不注册/非空恰一个/风险 Read/并发安全/不 concludesTurn/schema/描述/幂等）；ST-02 handler 参数非法 11 种全拒绝且零启动；ST-03 成功回执（factory 睡 300ms，handler <50ms、taskId/content、spec.m_taskId、brief 前缀+输出契约、配置强制 false）；ST-04 并发满拒绝传播（error 含上限）并释放后可再派；ST-05 父 `runTurnEx` 模型 tool_call→role=tool 收据，上下文无子结果、无 subagent-notice 提前注入；SC-01 真 child（独立 loop/bus/writer；echo 工具调用→最终文本；tokens150 缓存；子文件 header+turn+event_log/echo；无 subagent 工具；无 summary）；SC-02 edit 模式自定义 Write 工具被 confirm deny、handler 零调用且回合仍完成；SC-03 sticky 预取消→Interrupted/零 HTTP/tokens0；SC-04 vision true→loop 开启、false→关闭；SC-05 allowSubagent=true 才注册 subagent、factory 返回真 child；REAL-OPTIONAL 默认跳过。

## 三、真实 API 只读派单（本地配置，授权实测）

- 环境：`config/agent_settings.local.json`（gitignored）存在，`model=deepseek-flash`，有 key；`computer_use.enabled=true`、`image_input=false`（未泄露 Key）。命令：`$env:CLF_RUN_SUBAGENT_REAL='1'; .\bin\Debug\qa_CLFSubagentS2.exe`（从仓库根目录，真实 key 仅由 ConfigLoader 读取）。
- 流程：`loadFromFileWithEnv(local)` → `CLFPluginManager.loadAll()` 得 **4** 个插件 → 父 AgentLoop（加 builtin+plugin 工具，`setSecurityMode(Analyze)`，临时 historyDir）→ 真实模型 runTurnEx（用户明确要求调用 subagent 做只读任务）→ manager.waitForIdle → takeCompletions → 检查父上下文/子会话文件。
- **首次真实运行诊断**：`model=deepseek-flash plugins=4 parentStatus=0`；父模型成功调用 `subagent` 并收到回执；子任务 `sub-90235636` **Completed**，tokens **7329**，duration **1804ms**，textChars 260，结果明确“读取了 README.md 前 5 行…项目名称是 CLFCode”（只读、无修改）。首次读子文件太早仅见 header=1（writer 后台线程异步 drain；Task 仍保活 child）导致读取断言失败；未改产品同步语义，验收改为等待 drain（最多 3s）。
- **修正验收后重跑**：`CLF_RUN_SUBAGENT_REAL=1` 同进程 11 tests / **152 asserts 全过，exit0**。REAL 断言：local loaded、key 非空、插件>0、找到 `subagent`/`read_file`/`execute_command` 工具、父 Completed、父 role=tool 收据含 `started subagent readme-review`、taskId `sub-xxxxxxxx`、子 completion 恰 1 条且 Completed/tokens>0/text 含 `CLFCode`、父上下文不含子最终文本、无 `subagent-notice`、子文件位于 `<parentHistory>/subagents/<父stem>/<taskId>/*.jsonl`，header=1、turn≥1、event_log≥1、read_file 事件≥1、summary=0。
- 说明：真实运行消耗 local 配置 API 额度（约 7.3k tokens/次）；RERUN 仅作验收，不写 Key 到仓库。

## 四、未做/边界（不宣称）

- Repl 的 subagent pending/auto-wake/通知注入/`/subagent` 命令/`/clear` `/resume` `/exit` 级联、S3 通知/摘要跳过、S5 落盘/reconcile、S7 ConfigLoader/模板/提示词尚未实现；当前真实父 AgentLoop 只拿到工具回执，**不会自动处理子结果**（需 S4）。因此未做真实交互 TUI 的 subagent 端到端验收，也未用 CUA；不宣称 S2 是完整功能签收。
- `CLFAgentConfig` 的 subagent 四键仍未接 ConfigLoader/模板（S7）；真实 harness 手动设 maxActive/maxDepth/resultMaxChars。
- S2 main 已注册工具但 Repl 未传/消费 manager；交互运行若模型主动派子任务，结果将暂存 manager 队列直到后续 S4 接线。非交互 one-shot 同样暂无 drain。
- `maxDepth>1` 的递归子代理装配仅验证 spec allowSubagent/工具注册，不宣称完整深度行为（S1 H3 只验标志；实际嵌套经理/深度归属留待后续设计/S4+）。
- 真实 API 只跑只读 Analyze 派单；未写文件、未测试真实 API 下失败/取消（由 fake HTTP/Manager 自动化覆盖）。
