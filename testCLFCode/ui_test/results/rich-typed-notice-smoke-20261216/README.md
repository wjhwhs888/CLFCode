# §13.6 类型化 subagent 完成通知 tap — 真实 rich TUI 冒烟（2026-12-16 Round48）

- **性质**：开发者 CUA 冒烟，非正式人工 UI-M/阶段 PASS。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `3862a34` + 本轮类型化通知 tap 代码。
- **环境**：默认本地配置（rich/NO_COLOR/color off/verbose off；subagent_auto_wake 初始 true），local deepseek-flash；Windows Terminal `CLFCode UI smoke25 typed-notice`；CUA。未改配置文件。

## 实际观察

1. `typed-subagent-notice-body.png`（autoWake **on**）：
   - 用户请求父代理调用 subagent `typedcheck`；子代理真实调用 `execute_command` PowerShell Sleep3 → TYPED_OK 后总结。
   - 完成屏幕实际新增独立结果块（不是 user/assistant/legacy）：
     ```
     [OK] 子任务结果 · typedcheck · 完成 · 5s · 8113 tok
       1. 结论：完成
       2. 关键产出：未修改任何文件。命令退出码为 0，stdout 为 `TYPED_OK` …（后略宽窗截断）
       3. 未完成项与原因：无
       4. 需要父级知道的意外/风险/待决策点：无（仅调用了一次 execute_command，未触碰其他工具和文件）
     done
     ```
   - 标签/状态图标由类型化视图块（SubagentNotice）产生；NO_COLOR 下 Success 标题走 ASCII `[OK]`；正文是 completion 已截断文本（4行数字总结，单行宽度显示截断），不是解析 legacy 字符串。**没有第二个 legacy `⤷ 子任务 … 完成` 行**（rich 抑制生效，无重复）。
   - autoWake on 后既有父模型合成回合仍发生并最终显示 `done`；既有父通知/唤醒语义可见保留。
2. `/subagent off` 后命令响应 `子任务自动唤醒：关`（rich CommandOutput）。
3. `typed-notice-autowake-off.png`（autoWake **off**）：
   - 父代理再派发 `typedoff`，先答复 `waiting`。子代真实 Sleep2 → OFF_OK 完成；随后屏幕实际显示：
     ```
     [OK] 子任务结果 · typedoff · 完成 · 3s · 8248 tok
       1. 结论：完成
       2. 关键产出：… stdout 内容为 `OFF_OK` … stderr 为空 …
       3. 未完成项与原因：无
       4. 需要父级知道的内容：没有意外、风险或待决策点；全程仅调用一次 execute_command，未使用其他工具。
     ```
   - **autoWake off 时仍显示类型化结果通知**；通知之后没有新增的父模型最终答复（父仍是先前 waiting），证明不依赖自动唤醒；无 legacy `⤷` 行。
   - `/exit` 正常保存退出回 PowerShell、窗口关闭。
4. 两截图均为真实 deepseek-flash 工具路径，不是注入假事件；无临时 config/script，无须清理。

## 边界
- 真机只观察 **Completed + autoWake on/off**；Failed/Cancelled 的类型化构造/取消 tap 入队仅自动测试，未真机。
- 真机为 rich NO_COLOR（[OK]/[FAIL]/[STOP] fallback）；typed 通知 color-on 着色未另截图（tone 纯测试）。正文宽度截断是既有终端显示折行策略，不改变 copy 文本。
- autoWake off 后 pending notice 在下一次用户输入时仍进模型上下文逻辑未改，但未在本次真机继续发下一条用户消息验证；rich 下旧的“结果将在下次输入时提供”提示文本被类型化结果块替代（保留正文/身份，无该末尾提示）。
- 未测自动重试/重复终态真机、并发多通知顺序真机、resume只重放一次真机；Store/Auto tests部分覆盖。无正式 UI-M/golden/阶段 PASS。
