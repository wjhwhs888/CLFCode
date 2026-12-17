# 真实子代理一次响应两个工具调用 → F2 `execute_command · 第1轮 · 1/2步`（Round68 smoke37）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1 `903eb51` HEAD/`bbeefb1`代码基线（含Round61 scheduler-hook progress）；默认本地rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；无临时配置。

## 实际观察
- 父代理真实只调用一次subagent `twotool`，brief明确要求子的第一次响应**同时**发出两个tool_calls、两次execute_command：第一个PowerShell Sleep20→MULTI_ONE，第二个Sleep5→MULTI_TWO。
- `two-tools-progress-1-of-2.png`：活跃时F2实际显示
  `twotool · 运行中 · 16s · 执行工具 execute_command · 第 1 轮 · 1/2 步 · 最近活动 10s 前`
  即一次响应两个工具、total2，已实际完成1步、另一仍在运行；真实生产hook路径显示逐工具计数（此前只自动断言）。
- `typed-completion-f2-empty.png`：全部完成后 typed块 `[OK] 子任务结果 · twotool · 完成 · 23s · 8399 tok` + 子代理正文，自称两个命令在同一响应一起发并都成功返回MULTI_ONE/MULTI_TWO；父随后收到通知并解释；F2 `没有正在运行的任务`，ActivityBar消失；`/exit`正常回PowerShell、窗口关闭、进程0。
- **告警**：子代理正文对两个调用各自耗时/输出配对描述为“第一5秒/第二7秒”，并称与脚本20s/5s不完全一致；该时间是模型自述非UI测量，可能幻觉/配对混淆（实际任务总23s，与先执行Sleep20后再Sleep5的串行总和约25s接近）。不把模型耗时自述当真实progress数据；真实可断言的是F2 1/2步、typed total duration23s/tokens8399及两个输出标记最终出现。未截到0/2或2/2瞬时态。

## 边界
- 真实两个子调用名均相同`execute_command`，F2只显示工具名与步数，不展示每个参数；单次截图只证1/2，完整0→1→2过渡由本轮自动测试证明。
- 无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
