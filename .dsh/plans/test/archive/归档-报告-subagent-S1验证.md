# subagent S1「Manager 骨架（fake child）」自动化验证报告

- **日期**：2026-12-16
- **实现提交**：`fb9470f`（master，基于 `a089a2a`）
- **依据**：`.dsh/plans/design/设计-subagent机制与实现.md` v3 §3.2/3.3/4.1、§6.2 H1–H14、§七 S1；`.dsh/plans/test/测试-subagent-触发场景.md` v1.2；用户“**B授权，开工**”授权 B 后进入 S1。
- **结论**：**S1 自动化 PASS**——Debug 全量构建 exit0；全量 ctest **65/65 passed，11.67s**；`CLFCode.exe --version` = `v0.11.0`。仅 fake child 单元/集成验证；**未接真子 agent/工具/UI（S2+）、未执行真实 API/人工验收**。

## 一、实现落点（`fb9470f`）

| 文件 | 内容 |
|---|---|
| `src/CLFCore/CLFSubagentManager.hpp/.cpp`（新） | `CLFSubagentStatus`、`CLFSubagentTaskInfo`、`CLFSubagentCompletion`、`CLFSubagentSpec`、`ICLFSubagentChild`、`CLFSubagentManager`；复用 B1 `CLFAsyncTaskManager` 承载线程/队列/wake/join；launch 准入/校验/ID 随机前缀 `sub-`/spec 装配/子线程 factory；取消 handler 立即 `ctx.finish(Cancelled)`（取消优先 CAS）并 `requestInterrupt`；结果映射/空文本→Failed「子任务未产生最终回答」/失败诊断/子代理异常与 factory 异常→Failed diagnostic；按 `subagent_result_max_chars` UTF-8 安全头 60%+尾 40%+`…（已截断，完整过程见子会话文件）…`；tokens 完成时缓存并累计 `totalChildTokens`；`takeCompletions` 不 join；`hasPendingWork`/`waitForIdle`；`setAutoWake/autoWake`；`setParentSessionFileGetter`/`setParentSecurityModeGetter`/新增 `setParentVisionEnabledGetter`/`setParentDepth`；`reconcileSession` 为 S1 stub（S5 实现）。 |
| `src/CLFTypes/CLFTypes.hpp` | `CLFAgentConfig` 末尾追加 `m_subagentMaxActive=2`、`m_subagentMaxDepth=1`、`m_subagentAutoWake=true`、`m_subagentResultMaxChars=4000`。**S7 才接 ConfigLoader/模板/README**（S1 只用结构体字段）。 |
| `src/CMakeLists.txt` / `src/test/CMakeLists.txt` | 编入 `CLFSubagentManager.cpp`，注册 `qa_CLFSubagentManager`（链 `clf_core`）。 |
| `src/test/qa_CLFSubagentManager.cpp`（新） | 14 tests / 169 asserts（H1–H14 + spec 校验/规范/历史目录等附加断言）。 |

**spec 装配**：拷贝父 config 后强制 `m_stream=false`、`m_contextCompression=false`；`m_name` 控制符折空格/首尾裁剪/≤40 Unicode 码点；`m_securityMode` 取父当前模式 getter；`m_visionEnabled` 取父运行时 getter（未设时回退 config `image_input`）；`m_depth=parentDepth+1`；`m_allowSubagent=(depth<maxDepth)`；`m_historyDir` 由父会话路径 `…/<stem>.jsonl` → `…/subagents/<stem>`。

**取消语义**：`cancel()` 受理后 Handler 立即把任务 CAS 到 Cancelled（不入完成队列、不 wake），随后调 child->requestInterrupt；构造期/启动前取消先置旗标，worker 注册 handler 时立即执行或提前返回；取消后自然完成不再产生第二次终态；取消 handler 的 `m_tokens` 只在 child 真正返回后补记一次（不读运行中 child）。

## 二、实测结果

```powershell
cmake --build build --config Debug -j6
ctest --test-dir build -C Debug --output-on-failure -j6
.\bin\Debug\CLFCode.exe --version
```

| 项 | 结果 |
|---|---|
| Debug 全量构建 | exit 0 |
| 全量 ctest | **65/65 passed，Total Test time 11.67s，exit 0**（B 后 64 目标 + 新 `qa_CLFSubagentManager`） |
| `qa_CLFSubagentManager` | **14 tests / 169 asserts** 全过（单独运行 exit 0） |
| `--version` | `v0.11.0`，exit 0 |
| 回归 | 原 64 目标全部通过（`qa_CLFAsyncTaskManager`、`qa_CLFBackgroundShell`、`qa_CLFReplBackground` 等保持绿） |

## 三、H1–H14 实测映射

| 用例 | 实测断言要点 | 结果 |
|---|---|---|
| H1 | launch 返回 `sub-[0-9a-f]{8}`；listTasks Running/name/depth1/tokens0/startedAt；回执不等待；完成后 Completed 入队 | PASS |
| H2 | maxActive=2 第 3 个被拒 error 含 `上限`+`2`；完成释放后可再派 | PASS |
| H3 | maxDepth1→depth1/allowSubagent=false；maxDepth2→depth1/true；`setParentDepth(1)`→depth2/false；maxDepth1+parentDepth1→拒含“深度” | PASS |
| H4 | Completed 入队、wake 恰一次、字段/tokens321/duration≥0/totalChildTokens=321；取后队列空/无 pending | PASS |
| H5 | cancel 运行中→requestInterrupt 一次、child 返回 Interrupted 后无 completion/wake、totalChildTokens 补记55、重复 cancel false、listTasks 空 | PASS |
| H6 | child `run` 抛异常、factory 抛异常、outcome Error 均 Failed + diagnostic（child boom/factory boom/api failed），各入队一次 | PASS |
| H7 | Completed 但 m_text 空 → Failed、text 空、诊断含“未产生最终回答”、tokens17 保留 | PASS |
| H8 | cancel 后释放 child 自然 Completed → 队列空/wake0/active0，总 tokens 仍缓存77（单次） | PASS |
| H9 | 运行中直接析构 manager → 取消并 join：<2s、interrupt 一次、子线程已退出、无死锁 | PASS |
| H10 | 在 wake 回调内重入 `takeCompletions()` 立即拿到 1 条（worker 尚在收尾）不阻塞；主线程再取空 | PASS |
| H11 | maxChars=200，>2000+中文长文本 → 头 HEAD_MARK/尾 _TAIL_MARK 保留、含截断标记、长度≤200 字节、逐字节 UTF-8 合法 | PASS |
| H12 | factory 睡 300ms 时 `launch` 主线程耗时 <50ms；随后 factory 内创建 child、完成取到结果 | PASS |
| H13 | 无任务 `hasPendingWork=false`、`waitForIdle` 立即返回；运行中 waiter 阻塞到完成返回；未取 completion 仍 pending，take 后 false | PASS |
| H14/附加 | stream/contextCompression 强制 false；securityMode=`edit`/vision=true 继承；name 控制符折叠/40 码点截断；brief 空/超32768 拒绝；空 factory 拒绝；无 vision getter 回退 config.image_input；historyDir含 `subagents/<stem>`；depth/allowSubagent 正确 | PASS |

## 四、范围/未完成（不宣称）

- 本批仅 **S1 Manager 骨架 + fake child**；未实现 S2 真 `CLFSubagentChild` 装配、`CLFSubagentTool`/main 接线、子会话文件、真实 API 派发；`qa_CLFSubagentManager` 不走网络。
- 未实现 S3 通知注入/摘要跳过、S4/S4b 唤醒/Repl 无头 drain、S5 `subagent_launch/finish` 落盘与 `reconcileSession`（当前 stub 返回空）、S6 命令/级联、S7 ConfigLoader/模板/系统提示词；相关 P/A/M 用例未执行。
- `CLFAgentConfig` 的 subagent 四字段已追加（供 Manager 使用），**Loader 映射/模板默认仍属 S7 未做**；旧 ConfigLoader 测试仍全过。
- 未调用真实 API、未做人工验收；不宣称 subagent 功能已交付/签收。下一批为 **S2 真子 agent 装配**（或按用户指示）；S1 自动化结果不回填 L2/L3 报告。
