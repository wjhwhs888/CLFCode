# 报告-统一确认 CUA 中按 ESC 的场景实测

- **日期**：2026-12-16
- **基线**：已签收统一确认实现 `adf669a`；本场景修复提交于其后。
- **问题**：使用 CUA 过程中按 `Esc` 中断会怎么样？
- **证据目录**：`testCLFCode/consent_test/results/cua-esc-20261216/`（截图 01–05、07–11；`workspace/doc/contextHistory/*.jsonl` 3 个真实会话；`workspace/doc/log` 被 gitignore，仅本地）。

---

## 1. ESC 发生在“CUA 已触发、确认条正在等待选择”时 — 已真实 CUA/FTXUI/local 实测

真实 local `deepseek-flash` 触发 `computer_list_windows → computer_screenshot`；底部确认条显示三选项；此时按一次 `Esc`。

| 证据 | 实际观察 |
|---|---|
| `01-before-esc-confirm.png` | 截图确认条正在等待，动作“截取该窗口客户区截图”，三选项默认「本次允许」 |
| `02-after-esc-during-confirm.png` / `03-after-esc-stable.png` | 按 Esc 后确认条立即关闭；工具行显示 `computer_screenshot(...) - ✗ CUA_ACCESS_DENIED`；蓝色 `⏹ 已中断`；回到空闲输入框并恢复上次草稿；后台无继续调用模型/无残留确认条 |
| 真实会话 `2026-12-16_14-15-22_…jsonl` turn-1 | list_windows 成功；`computer_screenshot` 的 tool result：`{"cua":true,"error":"confirmation denied","error_code":"CUA_ACCESS_DENIED","status":"error"}`；整回合终止（不是"拒绝后让模型继续"） |
| `04-status-after-esc-deny.png` | `/computer status`：状态仍 `ready (generation 1)`，观察 `closed / denied 1`。CUA 会话开关未关闭；被拒窗口 token 进入 denied |
| `05-retry-same-token-after-esc.png` + turn-2 | 不重新 list_windows，用旧 token 再调 `computer_screenshot`：不再弹确认，立即 `CUA_ACCESS_DENIED: confirmation was already denied for this window token`；模型解释需重新获取窗口 token/用户同意 |

**结论（确认期 ESC）**：
1. 相当于对本次 CUA 确认选择「拒绝」并中断当前 Agent 回合：本次截图未派发、不会产生截图/动作副作用；模型该轮被中止，不会继续后续工具。
2. CUA 不会关闭：Manager 仍 `ready`；但该窗口 token 被拉黑（`denied 1`），同 token 后续 CUA 调用立即 `CUA_ACCESS_DENIED`，不是反复弹确认。
3. 要继续操作：重新 `/computer list_windows` 得到新 token（或 `/computer off`→`on` 重置）；下次仍先确认。
4. **与 F12 的区别**：`F12` 是 CUA Cancel——`CUA_CANCELLED`、不增加 denied、不拉黑 token、不主动中断整个 Agent；`Esc` 是中断回合，对 CUA 是普通拒绝语义（拉黑 token）。不要混用。

---

## 2. ESC 发生在“已允许、CUA 正在执行”时 — 代码路径审计发现缺口并修复

### 原实现的真实观察与缺口

- 用真实 local 模型对测试用 WinForms 窗口 `CLF CUA ESC Scratch` 允许 `computer_type_text`（输入 800 字符），在确认条按 Enter 后尽快按 Esc。
- `07-type-text-confirm.png`：真实 `computer_type_text` 确认条；`08-after-allow-then-esc-500ms.png`、`10-fixed-allow-then-immediate-esc.png`：由于该本机 CUA 输入很快完成，界面在 Esc 生效前已显示 `computer_type_text(...) - dispatched_unverified（已派发，待重新截图确认）`，随后出现 `⏹ 已中断`。最终会话 `2026-12-16_14-21-31_…jsonl` turn-1 记录 type_text `status:"dispatched_unverified", dispatched:true` 后才中断。**因此本轮真实操作没有稳定命中"已允许且在途"的时间窗**，不能宣称真实复现 cancel 的终态；该场景的结论由源码路径确认。
- 源码审计（`adf669a`）发现：`CLFInputHandler` 的 busy Esc/Ctrl+C 分支只调 `terminal->interruptFromUi()`；`CLFAgentLoop::setOutput` 的 onInterrupt 回调只置 `m_interrupted` 并 abort HTTP；`CLFCore::requestInterrupt()` 同样只置旗标/abort。**都没有调用 `cancelActiveComputerUseAttempt()`**（只有输入确认条内 F12 和空闲 F12 有调）。因此如果 CUA 动作已获允许且仍在途，旧实现的 Esc 可能只让 UI 显示已中断/丢弃后续回合，却不能通知 helper 停止剩余输入/动作；这是与已批准 CUA 设计"ESC/Ctrl+C interrupt：父发 cancel(B)、helper 检查点停发并尽力释放按键"不符的边界缺口。

### 修复（代码已改，自动化回归绿）

在 `CLFCore/CLFAgentLoop.cpp`：
1. `setOutput` 的 onInterrupt 回调（UI Esc/Ctrl+C 走它）设置 `m_interrupted` 后同步 `cancelActiveComputerUseAttempt()`，再 abort HTTP。
2. `requestInterrupt()` 同样在置旗标后取消当前在途 CUA Attempt。
3. `executeToolCalls` 的 CUA attempt observer：若中断旗标已置位（Esc 恰在"确认刚关闭、attempt 刚登记"的竞态窗口到达），立即取消新登记的 attempt；覆盖取消早于登记/晚于运行两向竞态。
4. `cancelActiveComputerUseAttempt()` 调用现有 `CLFComputerUseAttempt::cancel()`：Ready→PreCancelled 不派发；Running→在已有独立线程转发 backend.cancelActive（只转发一次），helper 按已批准设计检查点停发、尽力释放已按下单键并返回取消/partial/uncertain 终态；Manager 原有的在途取消/终态保真/幂等测试 `qa_CLFComputerUseManager` 继续全部通过。

**修复后预期语义**：
- 已允许且在途的 CUA 尝试收到 cancel，不再继续派发剩余事件；已实际进入目标窗口队列/已发生的部分输入**无法撤回**，结果应为 `cancelled`/`partial`/`uncertain` 中真实终态，模型应被提示检查目标状态，不能声称完全无副作用。
- Agent 回合仍终止（`⏹ 已中断`）；CUA Manager 是否保持 Ready/观察关闭按既有 cancel 终态处理，不等同 `/computer off`。要关闭 CUA 仍用 `/computer off` 或 F12 的取消/关闭入口。
- 由于真实型号动作在本机极快，本次未在真机精确命中在途窗口；自动化 `ctest 72/72 PASS`（末次 12.09s）与代码路径/既有 Attempt cancel 单测为修复验证依据。后续可另加可控慢动作的真实 smoke 补强。

---

## 3. 给使用者的简明结论

| 按 Esc 时机 | 会发生什么 |
|---|---|
| CUA 确认条显示中 | 取消本次确认 + 中断当前 Agent 回合；本次动作/截图未执行；CUA 仍 Ready；当前窗口 token 被拉黑，之后同 token 直接 `CUA_ACCESS_DENIED`；重新 list_windows 取新 token 后再确认。 |
| 已确认且 CUA 动作仍在途（修复后） | 中断 Agent 回合并通知在途 CUA Attempt cancel；helper 尽可能停发剩余输入/释放已按单键；已完成/已处理的输入不可撤回，结果可能 partial/uncertain。动作若在 Esc 生效前已完成，Esc 只中断 Agent 后续处理（本次真机 type_text 即此情况）。 |
| 平时/无确认且 CUA 空闲 | Esc 只走普通 Agent 中断/空闲双击退出逻辑，不关闭 CUA；要关 CUA 用 `/computer off`。 |
| 按 F12 | 与 Esc 不同：只取消当前 CUA 待确认/在途动作（或在空闲走既有急停入口）；不主动打断整个 Agent 回合；确认条内不拉黑 token。 |

---

## 4. 提交与清理

- 代码改动：`src/CLFCore/CLFAgentLoop.cpp`。
- 自动化：`ctest --test-dir build -C Debug --output-on-failure -j4` → **72/72 PASS，12.09s**（含已有 CUA 在途取消/幂等回归）。
- 真实测试进程 `CLFCode`、专用临时 WinForms `CLF CUA ESC Scratch` 均已结束，无 CLFCode/CLF CUA helper 残留；未对用户 Notepad 文档输入或修改任何内容。
- 证据未包含 local config/API Key；文档与截图提交于 master。
