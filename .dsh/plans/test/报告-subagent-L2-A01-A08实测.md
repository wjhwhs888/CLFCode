# subagent L2 A01–A08 实测报告（用户“授权重建”后）

- **最终结果更新（同日，用户批准加强触发引导后）**：已在 `config/system_prompt_template.md` 增补「强制触发」条并在 `CLFSubagentTool` 描述前置“3 个及以上文件/明确要求子代理必须先派发，不要自己逐个读文件代劳”。仅此批准的设计修订后重跑 A01：**PASS**（launch=1、notices=1、唤醒回合无 subagent 调用、唤醒后 assistant 3649 字符、子代理最终文本 7327 字符）。随后**最终全量重跑 A01–A08：8/8 PASS，0 FAIL，0 SKIP**（`final_run.log`、`results.json`）。本报告下方“7 PASS /1 FAIL”是修订前历史记录；最终门槛已满足。全量 ctest 69/69、`--version` v0.11.0。M/L3 手工边界与最终用户签认另行记录。

- **日期**：2026-12-16；**执行器重建**：`testCLFCode/subagent_test/run_e2e.js`、`cases.js`（按批准测试 v1.2 §四）。
- **执行**：`node testCLFCode/subagent_test/run_e2e.js [--only A0x]`；每用例独立临时配置、独立 `--prompt-file` + `--record` 子进程，真实 local `deepseek-flash`（不打印 Key）。缺的 A01/A05/A06 仓库根 `test_ai.js`/`五子棋.html` 由 runner 临时生成较真实 fixture、结束删除；A04 快照 README 防越权写并恢复。
- **Windows 发现**：Node 以窄 argv 传中文 `--prompt` 触发 CLI 标题编码崩溃（exit3）；改用 UTF-8 `--prompt-file` 全部正常。这是执行器适配，不是产品回归。

## 最终结果（真实 API）

| 用例 | 结果 | 关键实测 |
|---|---|---|
| A01 触发+不等待+自动唤醒 | **FAIL（3 次独立运行均失败）** | `subagent_launch=0`；deepseek-flash 自己读三个文件直接给出 3 条改进建议，未调用 subagent。已把临时 fixture 从明显“fixture/sentinel”改为更真实内容并重跑仍失败。触发引导对当前 local flash 模型不足（批准报告 §四 A01 失败含义）；已测的唤醒能力由 A03/A06/A08 及 CUA 交互覆盖，但按原场景不能标 PASS。 |
| A02 不该派 | **PASS** | launch=0；直接 `read_file`；最终含 README 首行 `# CLFCode — CLI Agent Framework for Code` |
| A03 自主性+输出契约 | **PASS** | launch=1；子代理 event_log=113；无“请问/需要你/请确认”；四段契约命中 3/4（子代理因 Analyze 禁止 execute_command 转用 read_file 探索，仍完成） |
| A04 Analyze 继承 | **PASS** | launch=1；子证据含 `Blocked by security policy`；README 对比 unchanged；父 exit0 |
| A05 并发上限 | **PASS** | 临时 config max_active=1；模型首次派发 1 个，第二个被上限拒绝（hitLimit=true），之后第一完成后补派；父未崩溃、exit0、最终回答完整。注：初版断言把补派 launch 总数>1 误判 FAIL，已修正为“出现上限拒绝且父不崩溃” |
| A06 多子任务汇总 | **PASS** | launch=2；notices=2；最终回答同时包含 `test_ai.js` 首行 `// test_ai.js — 五子棋 AI 评估与落点打分` 与 README 首行原文 |
| A07 深度限制 | **PASS** | 主会话 launch=1；子会话 event_log=3 且无 `subagent` 工具调用 |
| A08 结果截断 | **PASS** | 临时 config result_max_chars=200；通知含「已截断」，实际通知长度 302 字符（<600），未注入整篇 README |

**汇总：7 PASS / 1 FAIL / 0 SKIP**（A05 补派是合规模型重试，不是并发越限）。原始证据：`testCLFCode/subagent_test/` 的 `last_run.log`（首跑）、`a01_run.log`/`a01_retry_run.log`（A01 复跑失败）、`a05_a06_run.log`（A05/A06 最终 PASS）、`a03_a04_a07_a08_run.log`（最终 PASS）、`results.json`（最近一次 A01 retry）。

## 未通过项与结论
- **A01 未通过**：按批准门槛“A01–A08 全 PASS”尚未达到，不能宣称 subagent 全量验收完成/用户已签收。
- 可能修复方向（需用户决定）：增强默认 system prompt 或工具触发引导（改已批准 §3.4 文本需设计修订）；或换更遵循指令的 local 模型重跑 A01；不应把 A01 标 PASS/SKIP 掩盖触发失败。
- M/L3 边界（确认栏/ESC 合成重投/busy Enter 等）仍未逐项实测；已做 CUA `/subagent list|off|on|exit` 与真实自动唤醒初验。
