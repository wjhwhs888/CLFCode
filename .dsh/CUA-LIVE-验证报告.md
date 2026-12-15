# CUA LIVE 验证报告（2026-12-15；非整体验收 PASS）

## 环境与安全

- 分支 `feat/cua-low`；未推送远端。
- API key 仅运行时从用户指定的 `config/agent_settings.local.json` 读取到 `%TEMP%` 临时副本，启用 `agent.image_input=true` / `computer_use.enabled=true` 后立即删除；未打印/记录 key 值，未写入受版本控制文件。
- 测试项目：`E:\wjh_work\Project\ProjectClion\testCLFCode`。真实 API 为 `https://api.deepseek.com`，模型 `deepseek-flash`（视觉能力按 flash 兼容规则）。
- 仅使用 one-shot `--config <临时副本> --project-root <testCLFCode> --prompt-file <临时提示>`，并显式设置 `CLF_CUA_LIVE_AUTOTEST=1`。
- `src/main.cpp` 的 QA-only 开关只影响 one-shot：配置已解锁且环境显式设置时才自动 `Manager.on()` 等待 Ready 并自动 Allow CUA 动作（`stderr` 打 `[CUA-LIVE-QA] auto-approved action=...`，无正文/token）。交互模式、未设置环境时绝不启用。
- 测试目标均为新建的临时窗口/文件；结束后停止目标进程、删除临时配置副本，测试项目 git 状态与开始时一致（只有原有未跟踪项）。

## 1. 真实 API 基线（非 CUA）

只读提示读取 testCLFCode 的 README 并概括。`CLFCode.exe` exit 0，真实模型答复正确识别 CLFCode README 内容（CLI Agent Framework、FTXUI、分层架构等）。证明本地配置 key/模型/网络/普通 AgentLoop 可用。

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

## 5. 结论与未完成

- 真实 API 基线通过。
- 真实模型驱动真实本地窗口：list_windows、screenshot（视觉读取）、click（真实 caret/焦点变化）、type_text（外部校验文件确认）、press_key Enter（外部文件确认真实换行）已 LIVE 通过。
- LIVE 发现并修复了关键的“键盘消息投递给顶层窗口/缺 WM_CHAR”真实缺陷；修复已由真实 API 再验证。
- `computer_scroll` 本轮未通过真实模型 LIVE 验证（仅有既有真实 helper 滚轮消息测试）；F12/确认条真实终端手工 smoke 仍未做。
- 未执行真实模型修改 testCLFCode 文件的任务（仅真实 API 基线只读）；未签整体产品验收 PASS。
- 日志与校验文件位于 `%TEMP%\clf_cua_live_*` 与 `clf_cua_classic_text_*.txt`（临时）；本报告为脱敏摘要。临时配置副本已删除（检查剩余0）。
