# UI 界面信息显示优化 — V1-C rich 命令响应顺序修复（CommandOutput 有序时间线）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `6598de8`（/tasks 命令，已知输出仍在 legacy 基础缓冲致 rich 顺序混排）
- **依据**：上批 CUA 观察缺陷；设计 v1.2 §13.3 既有 `CLFViewBlockKind::CommandOutput` 合同/§3.1 有序 transcript 目标
- **状态**：**已修复 rich 下 `/tasks` 等命令响应排在 transcript 上方的问题：捕获命令输出→作为同一 Store 的 CommandOutput 终态块按时间线追加→Renderer 原行渲染；自动测试 + 真实 CUA 复测（/tasks→回复→/tasks 顺序正确）。** 非阶段验收。

## 一、根因与修复

- 根因：rich 模式下命令 handler 仍经 `ICLFOutput::emitContent` 直写 `CLFTerminal::m_contentBuffer`；`contentSnapshot` 恒先基础（banner/legacy直写）后 view，且基础缓冲没有时间线位置 → 命令响应总跑到全部对话上方，后续回合也无法把它排回历史位置。
- `CLFTerminal`：
  - 新增 `beginCommandCapture()` / `endCommandCapture()->vector<string>`；成员 `m_commandCaptureActive/Pending/Lines`。
  - `emitContent` 在捕获态（受 m_mutex 保护）把原样文本按 LF 暂存（不写 m_contentBuffer/m_pendingLine，不动模型流式状态）；空/无换行尾在 end 时收尾为最后一行。`clearContent` 清捕获状态。
- `CLFRepl::submit`：仅 rich (`m_viewAdapter && m_output dynamic_cast CLFTerminal*`) 在 `m_dispatcher->handle(input)` 外围 begin/end 捕获；`handled` 后、既有 `/clear /resume /exit` reset **之后**，把捕获行用 `\n` 连成文本交给 `m_viewAdapter->appendCommandOutput(text)`。若命令异常/未处理也先 end 再走原路径；legacy 完全不调用捕获，旧行为不变。
- `CLFViewTerminalAdapter::appendCommandOutput(text)`：按 LF 切行（保留中间空行/不造尾空行）、去 `\r`、`CLFAnsiParser::strip` 去 SGR、`CLFViewText::sanitizeUntrusted`；构造 `CLFViewBlock {m_blockId="command:<seq>", kind=CommandOutput,status=Ok, lines=..., trusted=true}` 作为 `BlockClosed` 经同一 `m_store.apply` 追加，再 `rerenderLocked`。`m_commandSeq` reset 后继续递增不重用。无标题，不造 ✓/成功符号，不走 Projector 领域事件。
- `CLFViewRenderer`：新增 `case CommandOutput` → 原样行（不加角色前缀/额外缩进），按 line tone/默认 Normal 硬换行；detailed/verbose 不重复展开。其它块分支不变。
- 结果：命令输出属于同一 store 的有序块——位于此前已发生的工具/对话之后、后续新回合之前；Ctrl+O 重投影/流式/终态冻结仍同 store。命令响应在 `/clear`/`/resume`/`/exit` reset 后仍可保留（如退出告别）。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| Adapter 测试（扩写） | `.\bin\Debug\qa_CLFViewTerminalAdapter.exe` | **PASS — 8 tests / 85 asserts**，exit 0（原 6 tests/58 asserts；新增两条用例） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **83/83 passed，12.78s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增两条测试：
1. `rich 命令捕获：emitContent 暂存不进基础缓冲；endCommandCapture 返回原行并清空`：先 `emitContent("banner\n")`；begin 后 emit `/tasks` 样行、青色 SGR 帮助行、无换行尾 → end 返回3行（原样含 SGR）；快照只有 banner；再一次 end 为空；之后普通 emit 又入基础缓冲。
2. `CommandOutput 有序时间线…`：先在 bus user/assistant（2行），appendCommandOutput 带青色 SGR/CRLF/两行 → 快照4行：原2行 + `/tasks output` + `第二行`（SGR已剥）；store块3最后kind CommandOutput/statusOk。再发新 TurnStarted/Finished → 快照6行顺序 `[hi,hello,/tasks output,第二行,> next,world]`（后续回合在命令之后）；Ctrl+O detailed 命令文本仍只1次；reset后store0/快照空，再append命令seq不复用 ID=`command:2` 且显示1行。

## 三、真实 TTY CUA 复测（开发者，非正式 UI-M）

证据 `testCLFCode/ui_test/results/rich-command-output-order-fix-20261216/`（README + 2 png），Windows Terminal 新窗口 `CLFCode UI smoke10 cmdorder`，NO_COLOR → rich color off，local deepseek-flash：
1. 启动 `/tasks` → `没有正在运行的任务`（`tasks-before-turn.png`）。
2. 输入 `只回复OK，不要调用工具。` → 显示 `> 只回复OK，不要调用工具。`、`OK`。
3. 再次 `/tasks` → `tasks-after-reply-then-tasks-ordered.png`：从上到下 banner/知识库 → 第一次 `/tasks` 输出 → 用户行 → `OK` → 第二次 `/tasks` 输出。**顺序正确**，修复前两条命令响应都会跑到 transcript 上方。
4. `/exit` 正常回 PowerShell，reset 后告别 `● 会话已保存。再见 — CLFCode` 可见；关闭窗口。

## 四、未做 / 偏差（不宣称）

- 只改 rich 路径；legacy（plain 未接）命令输出行为不变。`/help` 等命令原带 SGR 强调在 CommandOutput 转普通文本行时被 strip（未逐条真机验证 /help 外观）；命令输入回显仍不显示（既有 rich 行为）。
- 真实只测 `/tasks`×2 + `/exit`；`/clear`、带参 `/resume`、`/help`、`/model` 等仅经通用捕获/reset 代码路径与自动 adapter 测试，未逐条真机。
- 此修复针对 rich 对话/命令顺序，不改活动栏/Progress/通知 tap/完整 DiffCard 等其它缺口；无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 五、下一步

BackgroundShell ActivitySource；progress observer/ACT-10；或完整 DiffCard/plain/详情/其他工具 facts。
