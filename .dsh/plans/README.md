# plans 文档结构

开发过程分三个阶段，同一主题在三个阶段使用**相同的文件名**：

```
analysis/  现状、约束、影响面、风险
design/    方案、接口、数据流、取舍
test/      用例、验收标准、回归范围
```

例：主题 `agent-loop` → `analysis/agent-loop.md`、`design/agent-loop.md`、`test/agent-loop.md`

## 门禁

- 分析未批准，不进入设计
- 设计未批准，不进入编码与测试
- 测试未批准，不进入实现

每份文档开头写一行状态：`状态：draft | 已批准 | 已废弃`。

## 归档（由人决定，各阶段独立）

- 位置：`<阶段>/archive/`
- 触发：该阶段目标已达成，且这份文档不再需要修改
- 命名：原文件名加前缀 → `归档-<原名>.md`
- **允许部分归档**：例如设计已完成并归档，但分析里的问题仍未解决，则分析留在原地
- 归档只移动文件，不改内容；需要修改时先从 archive 移回

## 主题清单

| 主题 | 分析 | 设计 | 测试 | 当前状态 |
|---|---|---|---|---|
| 多模态图片输入 | `analysis/archive/归档-分析-多模态图片输入机制调研.md`（已批准并归档） | `design/archive/归档-设计-多模态图片输入.md`（**已批准 v2.4，2026-12-15 复核修订；已归档**） | 无独立测试方案文件（设计 §六为验收依据）；CUA/实机验收报告已在 `test/archive/`；本轮保留 `testCLFCode/` 测试证据 | **已归档（2026-12-16，补充归档）**：已实现并经 V1–V7 真实实机验收用户签认，随 v0.11.0 发布（2026-12-15） |
| subagent | `analysis/archive/归档-分析-subagent机制与实现要点.md`（已批准，已归档） | `design/archive/归档-设计-subagent机制与实现.md`（v3 已批准并归档；触发引导经用户批准加强） | `test/archive/归档-测试-subagent-触发场景.md`（已批准 v1.2 并归档）；证据 `test/archive/归档-报告-subagent-S0/1/2/3/4验证.md`、`归档-报告-subagent-L2-A01-A08实测.md`、`归档-报告-subagent-L3-M实测.md`、`归档-报告-subagent-真实集成与CUA初验.md`；执行器/截图/会话原始证据保留在 `testCLFCode/subagent_test/` | **已归档（2026-12-16，用户签收）**：S0–S9 完成；L1 ctest 69/69；L2 A01–A08 8/8 PASS；L3/M01/02/03/04/05/07/11 CUA PASS，M06/M10 用户接受现有证据 ACCEPTED，M08/M09 用户同意观察项；随 v0.12.0 发布 |
| 统一确认与会话内授权 | `analysis/archive/归档-分析-统一确认与会话内授权.md`（已批准并归档） | `design/archive/归档-设计-统一确认与会话内授权.md`（已批准并归档：独立 CLFConsentManager、CUA window token+actionType、7 类可授权/三选项、ask_user_question 多选+自由输入） | `test/archive/归档-测试-统一确认与会话内授权.md`（已批准并归档）；实测 `test/archive/归档-报告-统一确认与会话内授权实测.md`、`归档-报告-统一确认-CUA-ESC场景实测.md`；原始证据 `testCLFCode/consent_test/results/`（cua-consent-20261216、cua-esc-20261216） | **已实现、用户签认，随 v0.13.0 发布（2026-12-16）**：ctest 72/72 PASS；真实 local FTXUI/model/CUA/多模态主路径 PASS；实测修复 typed Enter、提问超时、ESC/Ctrl+C 未取消在途 CUA Attempt；默认模板 image_input=true、CUA 仅解锁需 /computer on；后续使用中触发边界再修 |
| 共享异步任务底座 + 后台 shell | `analysis/archive/归档-分析-共享异步任务底座与后台shell.md`（已批准并归档） | `design/archive/归档-设计-共享异步任务底座与后台shell.md`（已批准并归档） | `test/archive/归档-测试-共享异步任务底座与后台shell.md`（已批准并归档）；证据 `test/archive/归档-报告-共享异步任务底座与后台shell验证.md` | **已归档（2026-12-16）**：B1/B2 已实现（`34c9c00`），用户“B授权，开工”授权通过，自动化/真实进程测试全过；随 v0.12.0 发布 |
| CUA 电脑自动操作（产品功能） | `analysis/archive/归档-分析-CUA电脑自动操作.md`（已批准并归档，D1-D8 锁定；**D5 经用户 2026-12-15 批准收窄：无 modifiers/组合键**） | `design/archive/归档-设计-CUA电脑自动操作.md`（**已批准 v1.1，2026-12-15 复核修订；已归档**） | `test/archive/归档-测试-CUA电脑自动操作.md`（**已批准 v1.1 方案模板；2026-12-15 实现/验证已执行并签收，已归档**，证据入口见下） | **已归档（2026-12-15，用户决定）**：C-low/C-high 已实现；自动化 60 目标、真实 API/窗口 LIVE、真实 FTXUI 人工确认条/F12 smoke 已通过；用户签收 PASS，随 v0.11.0 发布（2026-12-15）。正式证据：`.dsh/plans/test/archive/归档-CUA-C-low-验证报告.md`、`.dsh/plans/test/archive/归档-CUA-C-high-进度报告.md`、`.dsh/plans/test/archive/归档-CUA-LIVE-验证报告.md`、`.dsh/plans/test/screen/图*.png`；原始 93 项编号未逐项回填测试模板 |
| UI 界面信息显示优化（长期） | `analysis/分析-UI界面信息显示优化.md`（已批准，含 DSHTerm 调研） | `design/设计-UI界面信息显示优化.md`（已批准 v1.2，含复核冻结契约 §十三） | `test/测试-UI界面信息显示优化.md`（**已批准 v1.0，2026-12-15 复核修订**；90 项未整体执行）；V0 基础验证 `test/报告-UI界面信息显示优化-V0基础验证.md`（新增自动化 17 tests PASS；非阶段验收） | **进行中（2026-12-16）**：V0 基础（`clf_view` 合同类型/ui 配置/纯策略/骨架）；V1-A `CLFTUI/CLFViewStore`（报告 `test/报告-UI界面信息显示优化-V1-A-ViewStore验证.md`）；V1-B `CLFView/CLFViewText`（报告 `test/报告-UI界面信息显示优化-V1-B-ViewText验证.md`）、`CLFUiProjector` 第一阶段（对话生命周期/过渡工具卡 + 工具事件 turnId，报告 `test/报告-UI界面信息显示优化-V1-B-Projector验证.md`）、核心工具 facts/typed outcome 投影（报告 `test/报告-UI界面信息显示优化-V1-B-ToolFacts验证.md`）、TurnError NoticeClass/瞬态槽/FinalError 去重（报告 `test/报告-UI界面信息显示优化-V1-B-NoticeClass验证.md`）、execute_command stdout/stderr/行数 facts 与正式摘要（报告 `test/报告-UI界面信息显示优化-V1-B-CommandFacts验证.md`）、read_file 实际范围/行数/大小 facts 与正式摘要（报告 `test/报告-UI界面信息显示优化-V1-B-ReadFacts验证.md`）、V1-C 纯文本 `CLFViewRenderer` 纯函数（报告 `test/报告-UI界面信息显示优化-V1-C-ViewRenderer验证.md`）**+ rich 接线（CLFTerminal view 层/CLFViewTerminalAdapter/legacy suppress/Repl/main 接 `Rich`，报告 `test/报告-UI界面信息显示优化-V1-C-接线验证.md`，真实 TTY CUA 冒烟可见）+ 进度混排修正（报告 `test/报告-UI界面信息显示优化-V1-C-混排修正验证.md`）+ Ctrl+O 全局 detailed 投影第一版（报告 `test/报告-UI界面信息显示优化-V1-C-CtrlO验证.md`，真实 TTY 切 detailed/compact 已冒烟）+ ui.verbose 选项接线与颜色 tone 32/33 修复（报告 `test/报告-UI界面信息显示优化-V1-C-Verbose与颜色验证.md`）+ 详情保留预算 256KiB/块、8MiB/store 与截断标记（报告 `test/报告-UI界面信息显示优化-V1-C-详情预算验证.md`，仅 ToolInvocation.copyText 自动测试）** 已落；**V2a Activity 合同/Hub（报告 `test/报告-UI界面信息显示优化-V2a-ActivityHub验证.md`）+ ActivityText 冻结词表/短标签/tokens/elapsed 纯函数（报告 `test/报告-UI界面信息显示优化-V2a-ActivityText验证.md`）+ ActivityPanel 排序/8行/溢出纯投影（报告 `test/报告-UI界面信息显示优化-V2a-ActivityPanel验证.md`）+ 真实 Subagent Manager ActivitySource（报告 `test/报告-UI界面信息显示优化-V2a-SubagentActivitySource验证.md`）+ CLFRepl Hub 注册/ActivityBar/F2 面板（报告 `test/报告-UI界面信息显示优化-V2a-ActivityBar与F2接线验证.md`，真实 subagent CUA smoke8：活跃 `⚡ 子代理 1 F2 查看`、F2行、完成自动清除）+ **真实 BackgroundShell ActivitySource（报告 `test/报告-UI界面信息显示优化-V2a-BackgroundShellActivitySource.md`，真实 CUA smoke11：`⚡ 后台任务 1 F2 查看`、F2 `运行中 · 13s`、完成通知后自动清除）**+ 只读 `/tasks` 命令（报告 `test/报告-UI界面信息显示优化-V2a-tasks命令验证.md`，真实 CUA smoke9 空/活跃/完成）+ **rich 命令响应顺序修复（报告 `test/报告-UI界面信息显示优化-V1-C-命令响应顺序修复.md`，命令输出经捕获/CommandOutput 块入有序时间线，真实 CUA smoke10 复测顺序正确）**；**V1-C 写操作 diff 计数与安全预览 copyText 第一阶段（报告 `test/报告-UI界面信息显示优化-V1-C-写diff事实第一阶段验证.md`）+ 真实 write_file CUA 冒烟（报告 `test/报告-UI界面信息显示优化-V1-C-真实写diff冒烟.md`）+ 尾换行幽灵计数根因修复并真机复测（报告 `test/报告-UI界面信息显示优化-V1-C-写diff尾换行修复.md`，11字节两行→+2 -0）+ web_fetch 状态/body字节/标记事实与 rich 标题（报告 `test/报告-UI界面信息显示优化-V1-C-web_fetch事实摘要.md`，自动测试）+ 真实 `web_fetch https://example.com/` CUA 冒烟 `HTTP 200 · 577 B`（curl 旁证 577 bytes；报告 `test/报告-UI界面信息显示优化-V1-C-真实web_fetch冒烟.md`）**；plain/详情美化分区/复制/锚定/完整DiffCard阈值折叠着色/ActivityBar/F2//tasks/真实 source/通知 tap/其他工具 facts 未完成；无正式 PASS 回填。观察项：`qa_CLFCuaWin32Windows` 上批首跑失败一次，复跑及本批通过 |
| 安装升级脚本 GitHub 兜底 | `analysis/archive/归档-分析-安装升级脚本GitHub兜底.md`（已批准并执行，已归档） | `design/archive/归档-设计-安装升级脚本GitHub兜底.md`（已批准并执行，含两次经批准的兼容/API 修订，已归档） | `test/archive/归档-测试-安装升级脚本GitHub兜底.md`（已批准并执行，已归档）；证据 `test/archive/归档-报告-安装升级脚本GitHub兜底验证.md` | **已归档（2026-12-16，补充归档）**：Gitee 主、GitHub 匿名 API/Release 回退；PS5.1/PS7 各 31/31、真网隔离安装通过；不改正常安装数据语义 |
| 升级配置缺失字段补齐 | `analysis/archive/归档-分析-升级配置缺失字段补齐.md`（已批准并执行，已归档） | `design/archive/归档-设计-升级配置缺失字段补齐.md`（已批准并执行，已归档） | `test/archive/归档-测试-升级配置缺失字段补齐.md`（已批准并执行，已归档）；证据 `test/archive/归档-报告-升级配置缺失字段补齐验证.md` | **已归档（2026-12-16，补充归档）**：新包模板递归只补缺失键；已有值/自定义字段不覆盖不删除；local 仅已存在才补；非法/写失败原文件不动；PS5.1/PS7 各 41/41、真实官方包隔离升级通过 |

> 2026-12-15：经用户决定，CUA 三阶段文档分别归档到各阶段 `archive/`；三份验收报告（C-low 验证、C-high 进度、LIVE 验证）作为测试证据一并归入 `test/archive/`。均仅移动并加 `归档-` 前缀，正文未改；`test/screen/` 截图未移动。归档文档与报告正文中的旧交叉引用按原样保留。
> 2026-12-16：用户指示收尾发布，已将共享异步任务底座/后台 shell 与 subagent 已完成的分析、设计、测试方案及全部验证报告按规则仅移动加“归档-”前缀至各阶段 archive/（正文未改）；随后 v0.12.0 发布。原始测试执行器、截图和会话 JSONL 证据保留在 testCLFCode/subagent_test/。

> 本目录为活跃工作副本，原文保留在 `.claude/plans/`（历史只读）。原 5 份文档于 2026-12-14 批准；2026-12-15 用户授权复核后，经各线独立复核修订并批准：多模态设计 v2.4（新增 §4.11 产品 CUA 截图接入硬合同、responseId/onTurnEnded/captureSeq、可信来源、sticky 重试/wrap-up、S1-S10）、subagent 测试 v1.2（外部 CUA 仅作界面验收助手；M10/M11 证据规则修正）、CUA 设计/测试 v1.1（隐私摘要顺序/显示与 ok 分支、生命周期、测试 seam/HelperCore、纯黑截图不再像素判错；用户明确收窄 D5：首批 `press_key` 仅白名单单键、不接受 modifiers/组合键，可靠组合键后置另立设计）、UI 测试 v1.0（outcome/确认前警告/verbose 限额/净化/Activity 身份/精确 diff 预算）。**依赖单向：产品 CUA 截图→模型看图强依赖多模态 v2.4 底座；多模态产品实现不依赖产品 CUA**。
> 长期 UI 专题：分析（含 DSHTerm 调研）已批准；设计 v1.2 经两轮独立复核批准（§十三冻结契约）；测试 v1.0 已于 2026-12-15 批准（默认摘要优先、Ctrl+O 全局详细 transcript、ui.verbose 调试等 oracle；全部未执行）。不改变 G0→M→C-high→S0→B→S1-S9 主序，不插队。**2026-12-15：G0→M→C-high 全部完成并随 v0.11.0 发布（master `49f5921`，Gitee origin 已推）；CUA 已由用户签收 PASS。2026-12-16：安装脚本 GitHub 兜底与升级配置补缺已完成验证；状态文档已同步（`f4d7201`）；subagent S0 已实现并通过自动化验收（代码 `c083c4c`，master 合并 `1363114`），证据 `test/报告-subagent-S0验证.md`；B（共享异步任务底座+后台 shell）分析/设计/测试均已批准；实现 `34c9c00` 已入 master，自动化验证 **ctest 64/64 passed 11.82s**（新 `qa_CLFAsyncTaskManager` 19/339、`qa_CLFBackgroundShell` 26/355、`qa_CLFReplBackground` 5/70 + 扩写 8 套件），报告 `test/报告-共享异步任务底座与后台shell验证.md`；真实 FTXUI/API 人工 smoke 未执行；用户“B授权，开工”后已启动 subagent S1：Manager 骨架（fake child）代码 `fb9470f`，`qa_CLFSubagentManager` 14 tests/169 asserts（H1–H14），全量 ctest **65/65 passed 11.67s**，证据 `test/报告-subagent-S1验证.md`；随后 S2 真子 agent 装配代码 `dded910`：`CLFSubagentChild`、`CLFSubagentTool`、builtin/main 接线，默认 `qa_CLFSubagentS2` 11 tests/126 asserts；用 local `deepseek-flash` 真实 API 只读派单 152 asserts 全过 exit0；全量 ctest **66/66 passed 11.80s**，证据 `test/报告-subagent-S2验证.md`；接着 S3 通知格式化/摘要与标题跳过代码 `ebaa2b2`：`formatSubagentNoticeText/makeSubagentNotice(s)`、摘要 API/降级与 extractTitle 跳过 subagent-notice/background-job-notice、adapter 历史弱化；新 `qa_CLFSubagentNotice` 6 tests/51 asserts，全量 ctest **67/67 passed 12.07s**，证据 `test/报告-subagent-S3验证.md`；S4 唤醒/UI（待按用户要求用 CUA 实测）及 S4b/S5–S9 未开工；用户约定界面核验用 CUA 实际测试、模型/key 用 local 配置。**详情见 `.dsh/PROGRESS.md` 顶部。

> 2026-12-16 发布收尾：subagent S0–S9 已获用户签收并随 v0.12.0 发布；测试证据保留在仓库，后续追踪以 PROGRESS.md、本索引及 archive 报告为准。

> 2026-12-16 补充归档：用户指示“三个文件夹中除了 UI 界面的文档，其他三个应也是完成了的”。已将多模态图片输入、安装升级脚本 GitHub 兜底、升级配置缺失字段补齐的分析/设计/测试方案及相关验证报告按规则仅移动加“归档-”前缀至对应 archive/（正文未改）；三个目录现仅保留长期 UI 专题的活动文档。活跃索引与进度中的引用已更新为归档路径。

> 2026-12-16 v0.13.0：统一确认与会话内授权分析/设计/测试方案及实测报告（含 CUA ESC 场景）用户签认后仅移动加“归档-”前缀到对应 archive/（正文未改）；三个目录仍仅保留长期 UI 活动文档；原始截图/会话证据保留在 testCLFCode/consent_test/results/。

> 2026-12-16 v0.13.1：升级脚本 `irm .../upgrade.ps1 | iex` 热修发布收尾；无新增或移动计划文档，归档状态不变。

> 2026-12-16 UI 线开工：用户“进入UI设计部分”，按已批准的分析/设计 v1.2/测试 v1.0 进入实现；V0 基础报告 `test/报告-UI界面信息显示优化-V0基础验证.md`、V1-A ViewStore 报告 `test/报告-UI界面信息显示优化-V1-A-ViewStore验证.md`、V1-B ViewText 报告 `test/报告-UI界面信息显示优化-V1-B-ViewText验证.md`、V1-B Projector 报告 `test/报告-UI界面信息显示优化-V1-B-Projector验证.md`、V1-B ToolFacts 报告 `test/报告-UI界面信息显示优化-V1-B-ToolFacts验证.md`、V1-B NoticeClass 报告 `test/报告-UI界面信息显示优化-V1-B-NoticeClass验证.md`、V1-B CommandFacts 报告 `test/报告-UI界面信息显示优化-V1-B-CommandFacts验证.md`、V1-B ReadFacts 报告 `test/报告-UI界面信息显示优化-V1-B-ReadFacts验证.md`、V1-C ViewRenderer 报告 `test/报告-UI界面信息显示优化-V1-C-ViewRenderer验证.md`、V1-C 接线报告 `test/报告-UI界面信息显示优化-V1-C-接线验证.md`、V1-C 混排修正报告 `test/报告-UI界面信息显示优化-V1-C-混排修正验证.md`、V1-C CtrlO 报告 `test/报告-UI界面信息显示优化-V1-C-CtrlO验证.md`、V1-C Verbose与颜色报告 `test/报告-UI界面信息显示优化-V1-C-Verbose与颜色验证.md`、V1-C 详情预算报告 `test/报告-UI界面信息显示优化-V1-C-详情预算验证.md`、V2a ActivityHub 报告 `test/报告-UI界面信息显示优化-V2a-ActivityHub验证.md`、V2a ActivityText 报告 `test/报告-UI界面信息显示优化-V2a-ActivityText验证.md`、V2a ActivityPanel 报告 `test/报告-UI界面信息显示优化-V2a-ActivityPanel验证.md`、V1-C 写 diff 第一阶段报告 `test/报告-UI界面信息显示优化-V1-C-写diff事实第一阶段验证.md`、V1-C 真实写 diff 冒烟记录 `test/报告-UI界面信息显示优化-V1-C-真实写diff冒烟.md`、V1-C 写 diff 尾换行修复报告 `test/报告-UI界面信息显示优化-V1-C-写diff尾换行修复.md`、V1-C web_fetch 事实摘要报告 `test/报告-UI界面信息显示优化-V1-C-web_fetch事实摘要.md`、V1-C 真实 web_fetch 冒烟记录 `test/报告-UI界面信息显示优化-V1-C-真实web_fetch冒烟.md`、V2a Subagent ActivitySource 报告 `test/报告-UI界面信息显示优化-V2a-SubagentActivitySource验证.md`、V2a ActivityBar/F2 接线报告 `test/报告-UI界面信息显示优化-V2a-ActivityBar与F2接线验证.md`、V2a /tasks 命令报告 `test/报告-UI界面信息显示优化-V2a-tasks命令验证.md`、V1-C 命令响应顺序修复报告 `test/报告-UI界面信息显示优化-V1-C-命令响应顺序修复.md`、V2a BackgroundShell ActivitySource 报告 `test/报告-UI界面信息显示优化-V2a-BackgroundShellActivitySource.md`、ui 配置模板/文档 `test/报告-UI界面信息显示优化-ui配置模板与文档.md`、`activity_bar=false` 真机边界记录 `test/报告-UI界面信息显示优化-activity_bar=false冒烟.md`、verbose/help 真机报告 `test/报告-UI界面信息显示优化-verbose与help真机.md`、混合 Activity 真机报告 `test/报告-UI界面信息显示优化-混合Activity真机冒烟.md` 为活动文档，三阶段计划正文未改；正式 90 项未整体执行。
