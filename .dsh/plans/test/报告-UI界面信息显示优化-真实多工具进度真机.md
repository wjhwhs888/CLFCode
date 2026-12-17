# UI 界面信息显示优化 — 真实子代理一响应多工具逐步 progress 真机（Round68 smoke37）

- **日期**：2026-12-16（Round68）；v0.13.1 `903eb51` docs/`bbeefb1` code；本轮仅证据/文档，无生产改动。
- **依据**：Round61 scheduler started/finished→AgentLoop逐工具progress；关闭Round61/63/66“多工具逐步仅自动Mock、未真机一响应多工具”的缺口（部分：真实目击1/2态）。
- **结论**：**真实deepseek-flash子代理按提示在同一个助手响应发出两次execute_command；F2真实显示 `twotool · 运行中 · 16s · 执行工具 execute_command · 第 1 轮 · 1/2 步 · 最近活动 10s 前`，证明多工具total=2/已完成1/当前运行工具名execute_command由新生产hook路径真实填充。** 完成后typed `[OK] 子任务结果 · twotool · 完成 · 23s · 8399 tok`+正文含MULTI_ONE/MULTI_TWO；F2空/活动条消失/父解释；/exit正常进程0。

## 执行
默认rich/NO_COLOR/autoWake on/local deepseek-flash，无临时配置。父只调用一次subagent `twotool`，brief明确：第一次助手响应同时发出两个tool_calls，两次execute_command；第一PowerShell Sleep20→MULTI_ONE，第二Sleep5→MULTI_TWO；一起发出后总结。真实F2截图 `two-tools-progress-1-of-2.png`：如上16s、第1轮、1/2步、最近活动10s前、ActivityBar子代理1。约6s后 `typed-completion-f2-empty.png`：typed结果块23s8399tok+子代正文（两命令都已返回，输出MULTI_ONE/MULTI_TWO）；F2空；父解释；/exit正常退出/窗口关/进程0。证据 `testCLFCode/ui_test/results/rich-real-multitool-progress-smoke-20261216/`（README+2png）。

## 诚实边界
- 只真实目击 **1/2** 中间态；未截到0/2或2/2瞬时；完整0→1→2与并行Completed非递减由Round61自动qa_CLFAgentLoop（顺序2echo、真实parallel peak2）保障。真实两调用同工具名、exclusive顺序run，不显示每个参数；F2 currentStep只是注册工具名execute_command。
- 子代最终自然语言称两命令各自5s/7s且与脚本20s/5s不完全一致——模型自述耗时可能幻觉/混淆，非宿主progress数据；真实可断言host duration23s、tokens8399、F2 1/2步、最终输出标记。未根据该自述判断底层耗时。
- 仍无正式UI-M/golden/90项整体回填/阶段PASS；错误重试取消/触顶observer边界、BackgroundShell progress、运行中tokens等仍缺；整体目标未完成active。
