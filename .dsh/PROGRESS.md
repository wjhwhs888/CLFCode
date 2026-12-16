# 进度

> 跨会话、跨机器的接手点。阶段变化时更新这里，不要依赖对话记忆。
> **2026-12-16 状态同步 + S0–S9 签收 + v0.12.0 收尾**：本页已收敛为当前权威状态。此前 2026-12-15 的逐切片实现日志已压缩，原文可从 git 历史读取：`git show e85965a:.dsh/PROGRESS.md`；更早历史以 `.claude/progress.md` 为准。

## 当前阶段

- **统一确认与会话内授权：已实现并完成自动化/真实 local CUA/多模态实测（2026-12-16，用户已签认通过）**：用户批准分析/设计/测试并授权 CUA+多模态实测（local model/key）。代码：独立 `CLFCore/CLFConsentManager`（7 类按 actionType，CUA scope=当前窗口 token，仅内存/会话；AllowOnce/AllowSession/Deny/Cancel/Timeout/generation/clearAll/listGrants）；ToolExecutor 与 CUA 统一走它；Terminal/ConfirmBar/InputHandler 三/两选项+Question 多选/清空/Chat about this…/纯输入框；`/computer trusts/reset` + off/clear/resume/exit clearAll；新 `ask_user_question` 仅交互根会话注册。**自动化 ctest 72/72 PASS**（新增 qa_CLFConsentManager 5/67、qa_CLFConsentRouting 3/25、qa_CLFAskUserQuestion 5/82）；**真实 FTXUI + local deepseek-flash + CUA/多模态主路径 PASS**：动态题面多选苹果+橙子、清空提示、Chat about this 中文、纯输入框中文、取消/超时；screenshot 三选项选 AllowSession 同窗口后续截图自动 captured、scroll 仍确认并 Deny、`/computer trusts` 显示 `cua.screenshot 窗#…`、`/computer reset` 空、off→on 新 token 重新确认；多模态读 HTTP415 正常。实现报告 `.dsh/plans/test/报告-统一确认与会话内授权实测.md`，真实证据 `testCLFCode/consent_test/results/cua-consent-20261216/`（35 截图+3 会话 JSONL）。实测发现并修复：typed Enter 提前 return 未唤醒、Question 59s→300s、UTF-8 空白判定。**报告 §5 如实列少量计划边缘组合未逐条真机/自动化（不宣称全量），用户已签认通过（“ok，更新文档，后续使用中触发边界再修”）；本期收口，后续实际使用发现/触发边界再修。**
- **补充归档（2026-12-16，用户指示“三个文件夹中除了 UI 界面的文档，其他三个应也是完成了的”）**：多模态图片输入、安装升级脚本 GitHub 兜底、升级配置缺失字段补齐三主题的 10 份已完成文档（分析/设计/测试方案及验证报告）已仅移动加“归档-”前缀至 `.dsh/plans/{analysis,design,test}/archive/`，正文未改；三个目录现仅保留长期 UI 专题活动文档。`.dsh/plans/README.md` 与本文件相关引用已更新至 archive 路径。
- **v0.12.0 发布收尾（2026-12-16，用户指示“该归档的归档…更新changelog打标签，提交推送，我去发布”）**：已完成 `VERSION` v0.11.0→**v0.12.0**、`CHANGELOG.md` 未发布→`## v0.12.0 (2026-12-16)`并补子代理触发/交互可靠性修复条目；README 更新当前版本/子代理最近完成与验收证据/文档入口；B 与 subagent 已完成的分析/设计/测试方案及 12 份报告仅移动加“归档-”前缀到 `.dsh/plans/{analysis,design,test}/archive/`（正文未改），计划索引链接已切换 archive；测试执行器 `testCLFCode/subagent_test/`、全部截图/会话 JSONL 原始证据**保留入库**作为测试证据。最终 ctest 69/69、`--version` v0.12.0、annotated tag `v0.12.0` 已提交并推送 Gitee master/tag；等待用户运行 release.ps1 发布。
- **subagent 主线 S0–S9 已完成并获用户签收（2026-12-16）**：用户回复“OK，签收”。最终证据：L1 ctest **69/69 passed**；L2 重建真实 local deepseek-flash 执行器 **A01–A08 = 8/8 PASS（0 FAIL/0 SKIP）**（`testCLFCode/subagent_test/final_run.log`、`results.json`）；L3/M01–M11：M01/M02/M03/M04/M05/M07/M11 **CUA PASS**，M06/M10 **用户签认现有截图证据 ACCEPTED**，M08/M09 **用户同意观察项 ACCEPTED AS OBSERVATION**；M05 修复重复 resume 提示缺陷、M02 修复最近完成列表、A01 经用户批准加强触发引导后 PASS、S4b `--record` 真实全链路与长标题子目录修复均已有提交和报告。报告总索引：`报告-subagent-S0验证.md`、`报告-subagent-S1验证.md`、`报告-subagent-S2验证.md`、`报告-subagent-S3验证.md`、`报告-subagent-S4验证.md`、`报告-subagent-L2-A01-A08实测.md`、`报告-subagent-L3-M实测.md`、`报告-subagent-真实集成与CUA初验.md`。**subagent 线可关闭/归档（归档移动仍按人决定）；下一主序待用户指定。**
- **L3/M 实测收尾（2026-12-16，用户签认/授权后）**：CUA 主导项 **M01 自动唤醒关闭排队注入、M02 /subagent 四形态（含 kill all）、M03 ESC 不杀子、M04 /exit 级联、M05 强杀孤儿+resume 幂等、M07 插件 quiesce、M11 视觉开关继承 = PASS（初步，待最终签认）**；M02 修复最近完成列表（`listRecent`），M05 修复重复 resume 孤儿提示幂等（`m_shownRecovered`）。用户接受现有截图证据，**M06/M10 = ACCEPTED（用户签认）**；用户同意观察项 **M08/M09 = ACCEPTED AS OBSERVATION（非 PASS/非门槛）**。M11：用户授权生成 `测试/image/http-415-连接异常.png`、会话内 `/vision on` 后子代理真实读图准确报告 HTTP 415 Unsupported Media Type（父无 images），`/vision off` 后子代理收到“图片已跳过”提示不报错不编造；证据 `testCLFCode/subagent_test/results/cua-M11-20261216/`、总表 `.dsh/plans/test/报告-subagent-L3-M实测.md`。仍由用户最终签认。
- **最终 L2 更新（2026-12-16，用户批准加强触发引导后）**：`config/system_prompt_template.md` 增加强制触发条、`CLFSubagentTool` 描述前置强制派发引导（批准的设计修订）。真实 local deepseek-flash **最终全量 A01–A08：8/8 PASS，0 FAIL，0 SKIP**（A01 launch=1/notice=1/唤醒后 assistant 非空/子文本7327字符）；`final_run.log`、`results.json`、报告 `报告-subagent-L2-A01-A08实测.md` 已更新；全量 ctest **69/69 passed**，`--version` v0.11.0。自动化与 L2 通过；M/L3 手工边界与最终签认仍待用户。
- **2026-12-16 用户“授权重建”后 L2 实测（进行中，未达全 PASS）**：重建 `testCLFCode/subagent_test/run_e2e.js` + `cases.js`，真实 local deepseek-flash 执行 A01–A08：**A02/A03/A04/A05/A06/A07/A08 = 7 PASS；A01 = FAIL（3 次独立运行 launch=0，模型自行读完三文件未派发）**；A05 初版测试断言误把完成后的补派计为并发越限，已修正并复跑 PASS。报告 `.dsh/plans/test/报告-subagent-L2-A01-A08实测.md`；证据日志在 `testCLFCode/subagent_test/`。A01 触发引导对当前 local flash 不足，按批准门槛不能宣称全量 PASS；需用户决定加强提示词（设计修订）或换模型重跑；M/L3 边界仍待逐项。
- **更新（2026-12-16，代码 `ad16566`）**：新增 `qa_CLFSubagentCommands` 1 test/21 asserts：`/subagent on/off`、`/resume` 列表不取消、`kill <id>`、`/clear`、`/exit` cancel+join、`kill all` 空表安全；全量 ctest **69/69 passed 12.15s**。**仍待完成（不宣称完整验收）**：确认栏激活/ESC 合成重投/busy Enter 等 S4 边界、A01–A08 全量真实 API 场景与逐项回填、完整 CUA 交互验收与用户签认；`testCLFCode/subagent_test` 的 L2 执行器不在当前工作区，需要补建或由用户提供。
- **最新（2026-12-16，代码 `bfdcfe5` + docs `8d7a500`；目标仍在进行）**：S4b 无头 `--record` 已实现并用 local deepseek-flash 真实跑通「派发→子代理 read_file→通知→父合成回答」（父 jsonl header/event_log/subagent_launch/subagent_finish/turn=2；子 jsonl header/turn/event_log）；长标题 Windows MAX_PATH 用确定性 `subagents/session-<hash>` 修复。S5 `qa_CLFSubagentPersistence` 1/33 asserts，全量 **68/68 passed**。S6 `/subagent` + `/clear` `/resume` `/exit` 级联初版；S7 ConfigLoader 4 键 + 模板 + system_prompt_template 子代理段 + README/config README/CHANGELOG 已补（本 docs 提交）。**CUA 实际交互初验**：经 Windows Terminal CUA 启动真实 TUI，`/subagent list`、`off`→关、`on`→开、`/exit` 正常退出截图确认；报告 `报告-subagent-真实集成与CUA初验.md`。**仍未完成**：A01–A08 全套场景/逐项 PASS 回填、S4/S6 命令 kill/clear/resume/exit 与确认/ESC 边界的专门自动化/CUA 全验、最终验收签认；不宣称设计与测试已全部完成。
- **最新：subagent S4「Repl 唤醒与通知注入核心」已实现并自动化通过（部分完成，2026-12-16，代码 `d795cea`）**：新 `CLFSubagentNoticeQueue`（pending/deferred/inflight/retry≤2/drop/clear）；`CLFRepl` 增 subagents 尾参、wakeCallback+latch/PostEvent、busyChecker activeCount、50ms/onIdle/InputHandler Custom 联动、`pollSubagentWake`（摘要行、autoWake off pending、on 合成回合）、`submitSubagentTurn`（无活动文件才 beginTurnSession、按 m_inputCommitted completeTurn、不写普通回显）、普通 submit 注入 pending+deferred；main 传 subagentManager；`qa_CLFReplBackground` 扩为 **8 tests/126 asserts**（S4-1/2/3）；全量构建 exit0、**ctest 67/67 passed 11.66s**、v0.11.0；报告 `.dsh/plans/test/报告-subagent-S4验证.md`。**S4 未完整验收：未用 CUA/真实 FTXUI、无 /subagent 命令、无 S4b 无头 drain、S5–S7 未做；下一步按用户要求用 CUA 实测 UI 并补命令/S4b。**
- **最新：subagent S3「通知注入与落库」代码/自动化已完成（2026-12-16，代码 `ebaa2b2`）**：`CLFSubagentManager` 增 `formatSubagentNoticeText/makeSubagentNotice(s)`（§4.3 系统通知头+task-notification 块、状态/整秒时长/tokens、Failed 诊断、XML 转义；每条 completion 独立 taskId 保持去重原子）；`CLFSessionSummarizer` API+降级、`extractTitle` 跳过 `subagent-notice` 与 `background-job-notice`；Terminal adapter subagent 历史弱化行；Replayer origin 已有。新增 `qa_CLFSubagentNotice` **6 tests/51 asserts**，扩 `qa_CLFTerminalEventAdapter` 15/64、`qa_CLFSessionReplayer` 8/34；**全量构建 exit0、ctest 67/67 passed 12.07s、--version v0.11.0**；报告 `.dsh/plans/test/报告-subagent-S3验证.md`。**未做 S4 Repl 唤醒/通知渲染、S4b 无头 drain、S5 launch/finish 对账、S6 命令、S7 配置/提示词；A01/A06/A08 首跑与 P 系列完整验收待后续；本批无 UI 项未用 CUA**。
- **最新：subagent S2「真子 agent 装配」已实现并通过自动化 + 真实 API 只读派单（2026-12-16，代码 `dded910`）**：新增 `CLFTools/CLFSubagentChild.hpp/.cpp`（§4.2 11 条：独立 loop/bus/writer、工具 builtin+plugin、继承安全模式/vision、confirm 一律拒绝、子目录 `<historyDir>/subagents/<父stem>/<taskId>/`、单回合 `runTurnEx`、tokens 缓存、requestInterrupt）；新增 `CLFSubagentTool.hpp/.cpp`（Read/并发安全/schema/描述/brief 前缀+四项契约/接 `getCurrentTurnId`）；`registerBuiltinTools(agent, CLFSubagentManager*=nullptr)` 扩展 + main 装配 Manager/工厂/getter；Manager `CLFSubagentSpec.m_taskId` 在子线程填 `ctx.taskId()`。新增 `qa_CLFSubagentS2`：默认 fake HTTP **11 tests /126 asserts**；`CLF_RUN_SUBAGENT_REAL=1` 本地 `deepseek-flash` 真实只读派单 **152 asserts 全过 exit0**（首次诊断 child Completed/tokens7329/1804ms/README 项目名 CLFCode；修正 writer async drain 等待后重跑全过）。**全量构建 exit0、ctest 66/66 passed 11.80s、--version v0.11.0**。报告 `.dsh/plans/test/报告-subagent-S2验证.md`。**未做 UI 唤醒/命令/落盘（S3–S9）；S2 无 UI 验收项故本批未用 CUA；用户要求后续需界面核验的用 CUA 实际测试（local 模型/key）**。
- **最新：用户“B授权，开工”后进入 subagent S1；S1 Manager 骨架（fake child）已实现并通过自动化验证（2026-12-16，代码 `fb9470f`）**：新增 `CLFCore/CLFSubagentManager.hpp/.cpp`（复用 B1 `CLFAsyncTaskManager`）：`CLFSubagentStatus/TaskInfo/Completion/Spec`、`ICLFSubagentChild`、`CLFSubagentManager`；launch 校验/准入（maxActive 1–4）/随机 `sub-8hex`/factory 在子线程；spec 强制 stream=false/contextCompression=false，继承 securityMode/vision/depth/allowSubagent/historyDir；取消优先 CAS（handler 立即 Cancelled + requestInterrupt，不入队不 wake）；child/factory 异常→Failed diagnostic；空最终文本→Failed「未产生最终回答」；结果按 `subagent_result_max_chars` UTF-8 安全头60%+尾40%+截断标记；tokens 完成缓存 + `totalChildTokens`；`takeCompletions` 不 join、`hasPendingWork/waitForIdle`、`setAutoWake/autoWake`、getter 注入。`CLFAgentConfig` 末尾追加 subagent 四键（ConfigLoader/模板仍属 S7）。新增 `qa_CLFSubagentManager` **14 tests / 169 asserts**（H1–H14+spec 附加）全过；全量 ctest **65/65 passed 11.67s**、`--version` v0.11.0 exit0。报告 `.dsh/plans/test/报告-subagent-S1验证.md`。**仅 fake child，未做真实 API/人工验收；S2 真子 agent 装配/工具/main 接线未开始；S3–S9 未开始**。
- **当前主线：subagent S0「回合终态与结构化结果」已实现并通过自动化验收（2026-12-16，提交 `c083c4c`，合并 `1363114`，已入 master）**。完成：`CLFTypes` 追加 `CLFSubagentNotice`/`CLFMessage.m_subtype/m_taskId`；`CLFEvents` 末尾追加 `TurnFailed`（现 24 个）及 `m_notices/m_origin/m_inputCommitted/m_errorText`；`CLFTurnInput/CLFTurnOutcome` + `runTurnEx`/`runTurn` 兼容壳；`finishTurn` 流式也返回全文、空文本不 addMessage；`runWrapUp` 返回结构化 outcome；错误路径发 `TurnFailed`；`requestInterrupt()` + sticky 预取消；`setOutput(nullptr)` 解绑旧回调；`Interrupted.m_inputCommitted` 未提交不落 turn 行；writer `TurnStarted` 无条件清状态、notices 落库、错误回合写 turn 行；codec `subtype/taskId` 往返且请求体不带；Repl 按 outcome 打印（`replTurnOutputText`）；适配器 `TurnFailed` 只停表。**自动化实测：构建 exit0、ctest 61/61 passed 12.02s、`--version` v0.11.0 exit0、qa_CLFTurnOutcome 11 tests/141 asserts 连跑5次全过；报告 `.dsh/plans/test/报告-subagent-S0验证.md`。未做真实 API 实机对话回归/用户签认，不宣称 S0 已签收。**
- **B（共享异步任务底座 + 后台 shell）已实现并通过自动化验证（2026-12-16，代码 `34c9c00`；测试方案经用户“批准”）**：B1 `CLFAsyncTaskManager`（稳定 job id、终态恰一次/Finishing、完成队列、wake、取消/回收、先落盘后通知）+ B2 `CLFBackgroundShellManager` 与宿主管辖 `run_command_background`（复用 `CLFProcessRunner` Job 杀树/输出限额/取消；`m_noTimeout` 末尾字段；risk=Command 确认门）+ `CLFBackgroundNoticeQueue`/Repl autoWake/busy/retry/`/background`/`/clear`/`/resume`/`/exit` 级联 + 五配置键/模板/README/CHANGELOG。**实测：构建 exit0、全量 ctest 64/64 passed 11.82s、`--version` v0.11.0 exit0；新 `qa_CLFAsyncTaskManager` 19 tests/339 asserts、`qa_CLFBackgroundShell` 26/355（含真实 Windows 进程）、`qa_CLFReplBackground` 5/70；扩写 8 个既有套件全过。报告 `.dsh/plans/test/报告-共享异步任务底座与后台shell验证.md`。未做真实 API/FTXUI 人工 BM、BS-19 P2、BR-04 e2e，不宣称 B 已签收。**
- **v0.11.0 已正式发布并获用户签收（2026-12-15）**：`master` 合并提交 `49f5921`，Release 包 `CLFCode-v0.11.0-win64.zip` 已上传 Gitee/GitHub。包含多模态图片输入与 CUA 电脑自动操作（C-low/C-high 自动化 60 目标 + 真实 API/视觉模型/窗口 LIVE + 真实 FTXUI 人确认条/F12 smoke，用户“OK，签收” PASS）。CUA 三阶段计划与验收报告已归档 `.dsh/plans/*/archive/`。
- **最新完成：升级配置缺失字段补齐（2026-12-16）**，提交 `6b0f7b1`，验证记录 `e85965a`。`install.ps1` 在新包移入、旧数据恢复后，以新包 `config/agent_settings.json` 为模板，对已恢复的 `agent_settings.json` 与原本已有的 `agent_settings.local.json` 独立递归只补缺失键；已有值/自定义字段/Key 不覆盖不删、不新建 local；无新增零改写；有新增才 UTF-8 同目录临时文件 + 原子 Replace；失败只警告不破坏安装。验证：PowerShell 7.7.1 与 Windows PowerShell 5.1 各 **41/41、467 asserts**，真实隔离升级 v0.10.1→v0.11.0 通过，真实用户安装未动。报告 `.dsh/plans/test/archive/归档-报告-升级配置缺失字段补齐验证.md`。
- **此前完成：安装/升级脚本 GitHub 兜底（2026-12-16）**，提交 `b3c037e`，验证记录 `52282a6`。Gitee 主、GitHub 匿名 API/Release 回退；同时修复 PS5.1 官方包解压兼容。PS7/PS5.1 各 **31/31、269 asserts**，真实网络隔离四组合通过。报告 `.dsh/plans/test/archive/归档-报告-安装升级脚本GitHub兜底验证.md`。
- 工作区：`master` 含 S0（`1363114` 合并 `c083c4c`）、B1/B2 `34c9c00`、S1 `fb9470f`、S2 `dded910`、S3 `ebaa2b2`（本轮报告/进度随附 docs 提交）；无运行中后台任务/子代理。`feat/cua-low`、`feat/multimodal`、`feat/subagent-s0` 为已合入分支，不再作为工作分支。**用户测试约定（2026-12-16）：需要界面核验的，使用 CUA 进行实际测试；模型与 Key 用 local 配置（不泄密）。**

## 新会话接手清单（先做）

1. 读本文件、`.dsh/plans/README.md`，再 `git status --short` / `git log -1 --oneline`；若出现别人改动先核对，不 `reset/clean`。
2. **S0 已完成自动化验收（2026-12-16，`1363114`）**：读 `.dsh/plans/test/报告-subagent-S0验证.md` 与 git 提交 `c083c4c`；仍待真实 API 实机对话回归/用户签认，若获反馈按缺陷根因修复。
3. **当前状态：S3 通知格式/摘要标题跳过已完成自动化（`ebaa2b2`）**。下一批 **S4 唤醒与 UI**（Repl pending/deferred/inflight、pollWake、InputHandler Event::Custom/setOnIdle/50ms兜底、通知渲染、autoWake/busy/confirm、合成回合 UX；需界面核验用 **CUA 实际测试** local 配置）；随后 S4b 无头 `--record` drain、S5 持久化对账、S6 命令/级联、S7 配置/提示词、S8/S9。S4 未开工。
4. M/CUA 已完成并签收，不再实现；长期 UI 线分析/设计/测试均已批准但**未实现、不插队**，等阶段边界或用户重排。
5. 保持本文件和 `.dsh/plans/README.md` 同步；新计划只写 `.dsh/plans/`，`.claude/plans/` 与 archive 不改。

## 实施排期

| 顺序 | 批次 | 前置/状态 |
|---|---|---|
| G0 | 批准与基线冻结 | 已完成（2026-12-15） |
| M | 多模态图片输入 | **已完成并经用户签认（2026-12-15）**；自动化 48/48，V1–V7 实机 PASS；随 v0.11.0 发布 |
| C-low | CUA 独立底层 | **自动化门禁通过，已合入并随 v0.11.0 发布（2026-12-15）** |
| C-high | CUA Manager/gate/工具/TUI/LIVE | **已完成并获用户签收 PASS，随 v0.11.0 发布（2026-12-15）** |
| S0 | subagent 回合终态与结构化结果 | **已实现并通过自动化验收（2026-12-16，`c083c4c`/合并 `1363114`）**；真实 API 实机回归与用户签认未做，不宣称签收 |
| B | 共享异步任务底座 + 后台 shell | **B1/B2 已实现、自动化验证通过（`34c9c00`）；用户已“B授权，开工”授权通过**；真实 FTXUI/API 人工 smoke 仍未执行 |
| S1 | subagent Manager 骨架（fake child） | **已完成自动化验证（`fb9470f`，14 tests/169 asserts，H1–H14）** |
| S2 | subagent 真子 agent 装配 | **已完成自动化+真实 API 只读派单（`dded910`，11 tests/126 asserts；real 152 asserts）** |
| S3 | subagent 通知格式化与摘要/标题跳过 | **代码/自动化通过（`ebaa2b2`，6 tests/51 asserts）**；Repl 消费/无头 L2 验收待 S4/S4b |
| S4 | subagent Repl 唤醒与通知注入 | **核心自动唤醒/注入已实现并单测通过（`d795cea`，8 tests/126 asserts）**；CUA/真实 TUI、`/subagent` 命令、S4b 无头 drain 未做 |
| S5–S9 | subagent 持久化/命令/配置/验收 | 未开工；测试 v1.2 的 A01-A08/M01-M11 未执行，仅 L0 预演有历史结果 |
| UI-L | 长期 UI 信息显示优化 | 分析/设计 v1.2/测试 v1.0 已批准；未实现、不插队 |
| 安装脚本次线 | GitHub 兜底 + 配置补缺 | 已完成并验证（2026-12-16）；不影响 C++ 主线排期 |

## 文档状态（当前事实）

| 主题 | 分析 | 设计 | 测试/证据 | 状态 |
|---|---|---|---|---|
| subagent | `.dsh/plans/analysis/分析-subagent机制与实现要点.md`（已批准） | `.dsh/plans/design/设计-subagent机制与实现.md`（**已批准 v3**，S0-S9） | `.dsh/plans/test/测试-subagent-触发场景.md`（**已批准 v1.2**）；证据 `报告-subagent-S0/1/2/3验证.md` | **S0、S1、S2、S3 已实现、自动化通过**（S3 `ebaa2b2`）；S4 下一步未开工；A/M 未执行，UI 尚未接入 |
| 共享异步任务底座 + 后台 shell | `.dsh/plans/analysis/分析-共享异步任务底座与后台shell.md`（**已批准，2026-12-16**） | `.dsh/plans/design/设计-共享异步任务底座与后台shell.md`（**已批准，2026-12-16**，`e930a59`+自审`f3520c6`） | `.dsh/plans/test/测试-共享异步任务底座与后台shell.md`（**已批准，2026-12-16 用户“批准”**）；验证报告 `test/报告-共享异步任务底座与后台shell验证.md` | **B1/B2 已实现、自动化验证通过（`34c9c00`）**；真实 FTXUI/API 人工 smoke 未执行，待用户签认；S1 可开工 |
| 多模态图片输入 | 已批准 | `.dsh/plans/design/archive/归档-设计-多模态图片输入.md`（已批准 v2.4） | V1–V7 实机签认 PASS | **已完成，随 v0.11.0 发布，已签收** |
| CUA 电脑自动操作 | `analysis/archive/归档-分析-CUA电脑自动操作.md`（已归档） | `design/archive/归档-设计-CUA电脑自动操作.md`（已归档） | `test/archive/归档-测试-CUA电脑自动操作.md`；三份签收报告同为 `test/archive/归档-CUA-*.md`；截图 `test/screen/` | **已完成并签收 PASS，随 v0.11.0 发布**；93 项以三份汇总报告签收，未逐项回填 |
| UI 界面信息显示优化（长期） | 已批准 | `.dsh/plans/design/设计-UI界面信息显示优化.md`（已批准 v1.2） | `.dsh/plans/test/测试-UI界面信息显示优化.md`（已批准 v1.0；90 项未执行） | 已批准，未实现，不插队 |
| 安装升级脚本 GitHub 兜底 | 已批准并执行 | 已批准并执行 | `test/archive/归档-报告-安装升级脚本GitHub兜底验证.md` | 已完成并验证（2026-12-16） |
| 升级配置缺失字段补齐 | 已批准并执行 | 已批准并执行 | `test/archive/归档-报告-升级配置缺失字段补齐验证.md` | 已完成并验证（2026-12-16） |

## 验证基线与记录

- **S4（部分，2026-12-16 实测，代码 `d795cea`）**：全量构建 exit0；ctest **67/67 passed，11.66s**；`qa_CLFReplBackground` **8 tests/126 asserts**（B 原 BR + S4-1 自动唤醒合成回合、S4-2 autoWake off 摘要+pending 下次用户输入注入、S4-3 deferred/retry/drop 状态机）；未做 CUA/TUI、S4b、S5–S7；报告 `.dsh/plans/test/报告-subagent-S4验证.md`。

- **S3（2026-12-16 实测，代码 `ebaa2b2`）**：全量构建 exit0；ctest **67/67 passed，12.07s**，exit0；`--version` v0.11.0 exit0；新 `qa_CLFSubagentNotice` **6 tests/51 asserts** 全过；`qa_CLFTerminalEventAdapter` 15/64、`qa_CLFSessionReplayer` 8/34 全过；报告 `.dsh/plans/test/报告-subagent-S3验证.md`。未做 S4 UI/无头 L2 A01/A06/A08、S5 对账、S6/S7；不宣称 S3 完整阶段验收（待后续）。

- **S2（2026-12-16 实测，代码 `dded910`）**：`cmake --build build --config Debug -j6` exit0；`ctest --test-dir build -C Debug --output-on-failure -j6` **66/66 passed，11.80s**，exit0；`--version` v0.11.0 exit0；`qa_CLFSubagentS2` 默认 fake HTTP **11 tests/126 asserts** 全过；`CLF_RUN_SUBAGENT_REAL=1` 用 local `deepseek-flash` 真 key 只读派单验收 **152 asserts 全过 exit0**（父工具回执、子 Completed tokens>0、子会话 header/turn/read_file event_log；父上下文无子结果/无 subagent-notice）。未接 Repl UI 唤醒/命令/持久化（S3+），未做 UI CUA；报告 `.dsh/plans/test/报告-subagent-S2验证.md`。

- **S1（2026-12-16 实测，代码 `fb9470f`）**：`cmake --build build --config Debug -j6` exit0；`ctest --test-dir build -C Debug --output-on-failure -j6` **65/65 passed，11.67s**，exit0；`--version` v0.11.0 exit0；`qa_CLFSubagentManager` **14 tests / 169 asserts** 全过（H1–H14+附加；fake child，不调真实 API/网络）；原 64 目标全回归。未做 S2 真 child/工具/主接线、S3–S9、真实 API/人工验收；报告 `.dsh/plans/test/报告-subagent-S1验证.md`。

- **B1/B2（2026-12-16 实测，代码 `34c9c00`）**：`cmake --build build --config Debug -j6` exit0；`ctest --test-dir build -C Debug --output-on-failure -j6` **64/64 passed，11.82s**，exit0；`.\bin\Debug\CLFCode.exe --version` 输出 `v0.11.0` exit0。新 target：`qa_CLFAsyncTaskManager` 19 tests/339 asserts、`qa_CLFBackgroundShell` 26 tests/355 asserts（含真实 Windows 进程）、`qa_CLFReplBackground` 5 tests/70 asserts；扩写 `qa_CLFCommandDispatcher` 15/156、`qa_CLFTurnOutcome` 12/183、`qa_CLFSessionWriter` 11/140、`qa_CLFMessageCodec` 19/98、`qa_CLFSessionReplayer` 7/30、`qa_CLFTerminalEventAdapter` 14/59、`qa_CLFConfigLoader` 10/114。未执行真实 API/FTXUI 人工 BM、BS-19 P2、BR-04 e2e、BP-11 压测，报告如实记录；不宣称 B 已签收。

- **S0（2026-12-16 实测，master 合并 `1363114` / 代码 `c083c4c`）**：`cmake --build build --config Debug -j6` exit0；`ctest --test-dir build -C Debug --output-on-failure -j6` **61/61 passed，12.02s**，exit0；`.\bin\Debug\CLFCode.exe --version` 输出 `v0.11.0` exit0。新增 `qa_CLFTurnOutcome` **11 tests / 141 asserts**（E1-E9、R1），单独连跑 5 次全过；`qa_CLFSessionWriter` 扩为 **10 tests / 115 asserts**、`qa_CLFMessageCodec` **18 tests / 84 asserts**、`qa_CLFEvents` **3 tests / 35 asserts**；既有 `qa_CLFAgentLoop` 回归全过。当时一次并行全量中 `qa_CLFCuaClient` 偶发失败一次（无错误输出），立即单独重跑与随后全量重跑均通过，记为既有 CUA 测试的待观察抖动，未改 CUA 代码。

- **v0.11.0 发布时**：`cmake --build build --config Debug -j6` exit 0；`ctest --test-dir build -C Debug --output-on-failure -j6` **60/60 passed，11.82s**；`.\bin\Debug\CLFCode.exe --version` 输出 `v0.11.0` exit 0。
- **配置补缺**：PS 7.7.1 / Windows PowerShell 5.1.26100.10248 各 **41/41、467 asserts**，exit 0；真实隔离升级旧 v0.10.1 模板 → 当前官方 v0.11.0 包通过；真实用户 local 配置哈希前后相同未写。
- **GitHub 兜底**：PS 7.7.1 / PS 5.1 各 **31/31、269 asserts**，exit 0；真实网络隔离四组合全过。
- 构建目录 `build/` 为本机 Visual Studio 18 2026 多配置：必须用 `--config Debug` / `-C Debug`，不要按 README 的 Ninja 单配置命令直接套用。

## 共享文件与并行纪律（必须遵守）

- **禁止并行写同一批共享文件**；当前 S0/subagent 是唯一实现线。完成后一次只推进一个批次，合并/提交前先 `git status`。
- 重点共享写入区：`src/CLFTypes/CLFTypes.hpp`、`CLFTypes/CLFEvents.hpp`、`src/CLFCore/CLFMessageCodec.*`、`CLFContext.*`、`CLFProtocolAdapter.*`、`CLFAgentLoop.*`、`CLFToolExecutor.*`、`CLFContextWindow.*`、`CLFSessionWriter.*`、`CLFSessionReplayer.*`、`CLFConfigLoader.*`、`src/CLFTools/CLFBuiltinTools.*`、`src/CLFTUI/CLFRepl.*`、`CLFInputHandler.*`、`CLFCommands.*`、`CLFReplView.*`、`CLFTerminalEventAdapter.*`、`src/CMakeLists.txt`/测试注册、`config/agent_settings.json`、系统提示词模板/README/CHANGELOG。具体以设计列出的为准。
- `CLFMessage`/Codec/Events/工具结果按已批准约束**末尾字段追加**，不重排/删发布枚举；禁止改 `src/CLFPluginApi/` 跨 DLL ABI；`CLFEvents.hpp` 已有枚举值只能追加。
- 每个可独立回退的步骤后：`cmake --build build --config Debug -j6` → `ctest --test-dir build -C Debug --output-on-failure -j6` → `.\bin\Debug\CLFCode.exe --version`；失败不要进入依赖它的下一步。真实 API 仅用于获批的 A01-A08/LIVE 等节点，控制次数。
- 推送只推 Gitee：`git push origin master`；GitHub 由 Gitee 镜像自动同步，不单独推 `github`。

## 历史入口

- 2026-12-15 及更早的逐切片日志（C-low 原语→Manager→Attempt/LIVE→发布签收的详细证据）：`git show e85965a:.dsh/PROGRESS.md`。
- 更早历史（v0.10.1 及以前）：`.claude/progress.md`（只读历史）。
- 归档文档只读；不得改 `.dsh/plans/**/archive/` 内容。
