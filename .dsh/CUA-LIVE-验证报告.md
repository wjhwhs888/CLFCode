# CUA LIVE 验证报告（2026-12-15；用户已签收 PASS）

## 环境与安全

- 分支 `feat/cua-low`；未推送远端。
- API key 仅运行时从用户指定的 `config/agent_settings.local.json` 读取到 `%TEMP%` 临时副本，启用 `agent.image_input=true` / `computer_use.enabled=true` 后立即删除；未打印/记录 key 值，未写入受版本控制文件。
- 测试项目：`E:\wjh_work\Project\ProjectClion\testCLFCode`。真实 API 为 `https://api.deepseek.com`，模型 `deepseek-flash`（视觉能力按 flash 兼容规则）。
- 仅使用 one-shot `--config <临时副本> --project-root <testCLFCode> --prompt-file <临时提示>`，并显式设置 `CLF_CUA_LIVE_AUTOTEST=1`。
- `src/main.cpp` 的 QA-only 开关只影响 one-shot：配置已解锁且环境显式设置时才自动 `Manager.on()` 等待 Ready 并自动 Allow CUA 动作（`stderr` 打 `[CUA-LIVE-QA] auto-approved action=...`，无正文/token）。交互模式、未设置环境时绝不启用。
- 测试目标均为新建的临时窗口/文件；结束后停止目标进程、删除临时配置副本，测试项目 git 状态与开始时一致（只有原有未跟踪项）。

## 1. 真实 API 基线（非 CUA）

只读提示概括当前项目 README。`CLFCode.exe` exit 0，真实模型答复正确识别 CLFCode README 内容（CLI Agent Framework、FTXUI、分层架构等）。证明本地配置 key/模型/网络/普通 AgentLoop 可用。**更正**：后续 §6 发现当时 `--project-root` 未切换进程 cwd；因此这次早期基线实际读到的很可能是启动器 CLFCode 仓库 README，而不是 testCLFCode 的 README。它只作为 API/模型连通性基线，不作为“读取目标工作区成功”的证据；修复 cwd 后 §6 的真实写入已独立验证发生在目标沙箱。

## 2. 首次真实 CUA LIVE：WinUI 3 Notepad

- 启动临时文件 `CLF_CUA_LIVE_QA_<stamp>.txt`，真实模型经六工具之一找到标题/窗口；helper Ready `cua-helper-0.1-c-low`。
- 确认序列（stderr）：screenshot→click→screenshot→type_text→screenshot→click→…→press_key→screenshot。
- 模型基于真实截图正确读出标题、正文 seed、行列号；鼠标点击使行/列变化（点击通道有效）。
- **发现失败**：两次 `computer_type_text` 与一次 `computer_press_key(Home)` 均返回 `dispatched_unverified`，但后续真实截图仍只显示 seed，正文无变化。模型如实报告未生效。
- 临时 Notepad 进程已强停（无保存）；非目标其他窗口未操作。

## 3. 对照真实 CUA LIVE：经典 Win32 WinForms TextBox（修复前）

为排除仅 WinUI 问题，启动临时 PowerShell WinForms 多行 TextBox（标题 `CLF_CUA_CLASSIC_QA`，窗口进程 pid 22760），TextChanged 将真实文本写入临时校验文件（独立于截图）。

- 模型实际调用列表/截图/点击多次；点击后截图能见 caret 移动/聚焦；`type_text` 多次与 `press_key Z` 均返回 dispatched，但真实 TextBox 文件仍仅 seed。确认不是 WinUI 单独问题。

### 根因

- Click/Scroll 在 helper 中先 hit-test 后代叶窗口，消息发到实际 EDIT 子控件。
- `TypeText`/`PressKey` helper 直接把消息投递给 Manager 传入的顶层 root HWND。WinForms/经典 EDIT 的实际键盘焦点在子控件（`GetGUIThreadInfo(thread).hwndFocus` 为 EDIT 子 HWND），顶层 root 收到不转发，故“已投递”却不产生文本。
- 另外只发送 `WM_KEYDOWN/WM_KEYUP` 的 Enter/字母对 EDIT 不会自动变成文本（缺系统消息循环的翻译），需补 `WM_CHAR`。

### 修复（已提交）

1. `CLFCuaHelperMain.cpp` 新增 `keyboardMessageTarget(root)`：按 root 线程 `GetGUIThreadInfo` 取 `hwndFocus`，仅当它是 root 自身或后代（`IsChild`）才作为 TypeText/PressKey 目标；否则回退 root（兼容旧测试窗）。
2. `CLFCuaInputPlan` 新增纯函数 `pressKeyCharUnit(canonicalKey)`：A-Z→小写字母、0-9、Space、Enter(`\r`)、Backspace(`\b`)、Tab(`\t`)；方向键/F 键/Delete/Escape 等不补。
3. PressKey 真实投递在 down/up 之间插入一个 WM_CHAR fallback；纯 `planPressKey` 仍保持原 down→up 两事件测试钉子。type_text 本来逐字符 WM_CHAR，只修目标窗口。
4. `qa_CLFCuaInputPlan` 追加该映射/无 fallback 键断言及纯 plan 仍两事件回归（现 7 tests / 102 asserts，目标通过）。`qa_CLFCuaWin32Process` 23 tests / 293 asserts 通过。

## 4. 修复后真实 CUA LIVE 验证

### 4.1 type_text（真实模型 + 真实 API）

同一 WinForms 目标；提示找窗→截图→点击聚焦→重新截图→type_text `CLF-CUA-LIVE-OK-2026`→重新截图。

- stderr：`[CUA-LIVE-QA] ready helper=cua-helper-0.1-c-low`；自动确认序列 screenshot→click→screenshot→type_text→screenshot。
- 模型基于截图实际报告：`CUA classic target seedCLF-CUA-LIVE-OK-2026`，确认文本出现。
- 独立真实 TextBox 文件内容：`CUA classic target seedCLF-CUA-LIVE-OK-2026`。**type_text 真实生效。**

### 4.2 press_key Enter + 再 type_text

- 修复前对照提示发 Enter 后截图无换行，实际文件无换行（见 §3 的 press_key Z/Keyboard 失败）。
- 补 WM_CHAR fallback 后，真实模型找窗→截图→点击→截图→press_key `Enter`→截图：模型明确观察到出现新行；随后 type_text `PRESS-OK-2026`→截图确认新行文字。
- 独立真实 TextBox 文件最终内容（两行）：
  ```
  CUA classic target seedPRESS-OK-2026CLF-CUA
  PRESS-OK-2026-LIVE-OK-2026
  ```
  可确认 Enter 真换行、第二次 type_text 真写入。**press_key 的 Enter 与 type_text 修复后均真实生效。**
- 说明：模型对截图的文本复述有一处把 `-LIVE` 位置读错，但磁盘上的 TextBox 校验文件与换行/插入事实一致；以独立校验文件为准。此模型误读不改变输入实际成功结论。

## 5. 真实模型 computer_scroll LIVE（补充通过）

- 临时 WinForms `RichTextBox`：标题 `CLF_CUA_SCROLL_LIVE_QA`，140 行 `LINE 001...`，`ScrollBars=ForcedVertical`；UI Timer 约 80ms 将独立观测值写入临时状态文件：`firstVisible=<最上方可见行索引>`（0 基）与 `lines=141`。
- **向下**：初始独立状态 `firstVisible=0`；真实模型提示只许 CUA 工具，找窗→截图→`computer_scroll(x=300,y=240,delta_x=0,delta_y=-5)`→截图→再次向上/向下确认。stderr `[CUA-LIVE-QA] auto-approved action=scroll` 多次；模型截图从 LINE 001 变到后续行；最终独立状态 `firstVisible=21`、`lines=141`（确实向下滚动）。
- **向上**：同一窗口当前独立状态 `firstVisible=21`；真实模型截图报最上 LINE022→用 `computer_scroll(x=300,y=200,delta_x=0,delta_y=3)`→截图 LINE016→再向上同样→截图 LINE004。stderr 两次 `auto-approved action=scroll`；最终独立状态 `firstVisible=3`（21→3，确实向上回滚）。模型对其中较早截图因历史图片省略提示无法当前复核，但独立观测器状态 21→3 为硬证据；上升方向验证通过。
- 结论：**computer_scroll 真实模型 LIVE 已通过向下/向上两方向**；每次返回 `dispatched_unverified` 后模型都重新截图核实，符合契约。未要求 delta 与固定行数等比例（滚轮步长由控件决定）。

## 6. 真实模型修改项目文件 LIVE（发现并修复 --project-root 缺陷）

- 为避免写脏用户原始 `testCLFCode`，复制到 `%TEMP%\clf_cua_live_edit_*` 一次性沙箱；记录运行前全部文件 SHA-256 快照（排除 `.git`）。
- 提示真实模型："在当前项目根目录创建唯一新文件 doc/cua_live_probe.md，内容严格两行 `# CUA LIVE Probe` / `REAL-MODEL-WRITE-OK`，不改其他文件、不运行命令"；真实 API one-shot，`--config <local>` `--project-root <沙箱>` `--prompt-file` `--allow-write`，未启用 CUA 自动开关。
- **首次 LIVE 发现缺陷**：模型答复“已创建/回读一致”，但沙箱目标不存在；搜索发现文件实际写到启动器 cwd（CLFCode 仓库）的 `doc/cua_live_probe.md`。读取真实内容为 `# CUA LIVE Probe\nREAL-MODEL-WRITE-OK\n`（37 字节 LF），确认模型工具执行了写入，但 `--project-root` 只用于配置/日志/历史路径拼接，未切换 `std::filesystem::current_path`；插件 fileops/命令以进程 cwd 为 workspaceRoot，导致相对路径误写启动目录。已记录并删除仓库误写文件。
- **修复**：`src/main.cpp` 在解析 `--project-root <path>` 后调用 `std::filesystem::current_path(u8path(projectRoot), ec)`，失败明确报错退出；随后配置仍可用绝对 `--config` 加载。重新构建。
- **修复后真实 API 复验**：全新沙箱副本，同一提示，历史无关。exit0；模型答复写入 `doc/cua_live_probe.md`；独立确认**目标沙箱** `doc\\cua_live_probe.md` 存在、37 字节、转义内容 `# CUA LIVE Probe<LF>REAL-MODEL-WRITE-OK<LF>`；启动器仓库无 probe 文件。运行前后文件快照差异：仅 `ADDED doc\\cua_live_probe.md` 及测试运行自身日志 `CHANGED doc\\log\\clf_agent.log(.old)`；无其他已有文件变更。沙箱整目录随后删除，原始 testCLFCode 未改。
- 结论：**真实模型创建项目文件 LIVE 修复后通过**；发现并修复第二个真实缺陷（--project-root workspace cwd）。

## 7. 真实 FTXUI 终端人工确认条 / F12 手工 smoke（用户实机完成，通过）

- 环境：真实 Windows Terminal/Windows PowerShell 交互运行 Debug `CLFCode.exe --config <临时本地配置副本> --project-root testCLFCode`；**未设置** `CLF_CUA_LIVE_AUTOTEST`（`Test-Path Env:...` 为 False），使用临时 Notepad 目标 `CLF_CUA_MANUAL_TARGET.txt`（PID 14324）。证据为 `.dsh/plans/test/screen/图1.png`…`图14.png` 及 `图6-1/6-2`，均由用户手工操作/截图。
- `/computer on`：图1 先显示初始 `disabled (generation 0) / closed / denied 0`，开启后 `ready (generation 1) / closed / denied 0`。
- 正向 screenshot 确认：图2 显示真实确认条“● 电脑自动操作确认（仅本次）/ 动作: 截取该窗口客户区截图 / 窗口 CLF_CUA_MANUAL_TARGET.txt - Notepad / Notepad.exe PID 14324 / 确认·返回”；无 token/raw HWND/path/正文。按 Enter 后图3 `captured（已捕获，等待模型实际收到图）`，真实视觉模型读出正文 `manual ftxui smoke target`、26 字符、CRLF/UTF-8；无第二次确认。
- screenshot pending F12：图4 为第二次 screenshot 确认条；按 F12 后图5 返回 `✗ CUA_CANCELLED`，模型引用 `status:"cancelled", error_code:"CUA_CANCELLED", dispatched:false, uncertain:false, error:"confirmation cancelled by user"`（不是 ACCESS_DENIED），模型停止未重试；同图 `/computer status` 为 `ready (generation 1) / 观察: closed / denied 0`。图7-9 是另一次 screenshot pending F12 重复，同样 CANCELLED/denied0（图7 为截图确认条，图8 CANCELLED，图9 status）。
- 同 token 未拉黑：图6-1 用先前返回的同一 token 重新出现确认条；图6-2 按 Enter 后 `captured` 并再次正确读图，未 ACCESS_DENIED/CANCELLED。期间有一次由助手手抄 token 错一字符（图6）返回 `CUA_WINDOW_INVALID`，属于输入错误对照，不是产品失败；用从图5放大核对后的正确 token 重试即通过。
- type_text 确认条隐私：图10 显示动作 `向该窗口输入文本`、窗口/应用/PID 正确，**画面不含正文 `MANUAL-F12-TEST`**、无 token/路径。该次用户先截图后等待超过 60s，最终图11 返回 `CUA_ACCESS_DENIED / error:"confirmation denied"`，图12 `/computer status` 为 `denied 1`，token 被拉黑——这是 Confirmation 非 Allow/超时的普通拒绝路径，不是 F12 Cancel；提供 Deny 对照：Cancel denied0 vs 非 Allow denied1、ACCESS_DENIED。之后调用 `computer_list_windows` 刷新 token/清 denied。
- type_text pending F12 成功：图13 新一轮 list→新 token→screenshot `captured`→`computer_type_text(window=...,text MANUAL-F12-TEST)` 得到 `✗ CUA_CANCELLED`；模型引用 `status:"cancelled", error_code:"CUA_CANCELLED", error:"confirmation cancelled by user", dispatched:false, uncertain:false`，明确未输入 `MANUAL-F12-TEST`、无 sent_utf16_units、未重试。图14 `/computer status` 为 `ready (generation 1) / closed / denied 0`。**真实 type_text pending F12 Cancel 通过。**
- 结论：真实 FTXUI 确认条正向 Allow、screenshot pending F12 Cancel、type_text pending F12 Cancel、Cancel 不拉黑/同 token 重试、非 Allow denied+1 对照均实机通过；确认条不含正文/token/路径。人工 smoke 不替代自动化测试，两者共同构成证据。

## 8. 结论与未完成

- 真实 API 连通性/模型基线通过（早期基线的工作区归属已按 §6 更正，仅证明 API/模型可用）。
- 真实模型驱动真实本地窗口：list_windows、screenshot（视觉读取）、click（真实 caret/焦点变化）、type_text（外部校验文件确认）、press_key Enter（外部文件确认真实换行）、**computer_scroll 向下/向上（独立 firstVisibleLine 0→21→3）** 已 LIVE 通过。
- 真实模型创建沙箱项目文件独立 SHA-256 快照/diff 验证通过（修复 `--project-root` cwd 后）。
- LIVE 发现并修复了两个真实缺陷：①键盘消息投递顶层/缺 WM_CHAR；②`--project-root` 未切换 cwd 导致相对路径工具误写启动目录。两项均由真实 API 再验证。
- 真实 FTXUI 终端人工确认条/F12 手工 smoke 已由用户实机完成并通过（§7，截图 `.dsh/plans/test/screen/图1–14` 与 `图6-1/6-2` 随签收提交入库；截图含 opaque token/临时本地路径但无 API key/输入正文）。
- **非阻塞边界**：未让真实模型直接修改用户原始 testCLFCode（在一次性完整副本验证，保护原项目）；未重新做“按返回选择普通拒绝”的单独手工截图（超过60s非 Allow 已提供 ACCESS_DENIED denied1 对照）；InputHandler 事件级F12自动单测未补（真实人工 smoke 已通过）。
- **用户于 2026-12-15 审阅上述证据后明确回复“OK，签收”**：C-high/CUA LIVE 验收签收 PASS；签收记录见本提交与 `.dsh/CUA-C-high-进度报告.md §0`。
- 日志与校验文件位于 `%TEMP%\clf_cua_live_*` 与 `clf_cua_classic_text_*.txt`（临时）；本报告为脱敏摘要。临时配置副本已删除（检查剩余0）。
