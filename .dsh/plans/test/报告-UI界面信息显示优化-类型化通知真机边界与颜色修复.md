# UI 界面信息显示优化 — 类型化通知真机边界（autoWake off 下次输入交付）与 color-on 正文tone修复

- **日期**：2026-12-16（Round49）
- **基线**：v0.13.1；`7712d23` + 本轮小修
- **性质**：补强 Round48 typed subagent completion tap 的真机边界；开发者 CUA，不是人工验收。
- **结论**：**autoWake off 时新类型化结果块仍即时显示，且原有 pending notice 在下一次用户输入继续注入模型，父模型实际答出唯一标记 `ALPHA_PENDING_731`。color-on 首次真机发现 typed 正文整块继承绿色；将正文显式设为 Muted 后复测标题绿/正文灰，修复生效。**

## 一、autoWake off 后续输入真机（smoke26）
- 临时配置副本仅 ui.color=always（额外用于颜色观察），脚本移除NO_COLOR；日志 rich color=on activitybar=on verboseoff；temp即删。默认本地deepseek-flash。
- 会话 `/subagent off` 得 `子任务自动唤醒：关`；请求派发 `colorcheck`，父只回 `waiting`；子代理真实 Sleep2→`ALPHA_PENDING_731` 完成。autoWake off 后没有新父合成回合，但屏幕即时出现 typed 块（标题 `✓ 子任务结果 · colorcheck · 完成 · 3s · 8116 tok`，正文结果）。
- 随后用户实际发问 `刚才 colorcheck 子代理的结果是什么？只回复其中的英文大写标记。` → 父回复 **`ALPHA_PENDING_731`**。这补足 Round48 未做项：typed显示之外，原 `m_subNotices` pending→next user input模型上下文仍工作，不因 rich 抑制 legacy emitContent 而丢 pending。`/exit`正常；temp已删。
- 证据 `rich-typed-notice-colorpending-smoke-20261216/typed-notice-color-on.png`、`pending-delivered-next-input.png` + README（修复前截图保留）。

## 二、color-on typed正文颜色问题与修复
- **观察**：smoke26 color-on 截图标题Success绿之外，正文“colorcheck 回报：”/编号/命令输出整块也绿色。Round48只测NO_COLOR未发现。正文行之前为 `CLFViewTone::Normal`；Renderer/Adapter `colorize` 对Normal不包SGR，而Success标题包 `32m…0m`。疑似终端/宿主渲染使后续普通正文继承前一行绿色。
- **修复**：`CLFSubagentNoticeView.cpp` 将结果正文行tone改为显式 `CLFViewTone::Muted`（次要信息灰；仍带reset）；标题Ok绿/Failed红/Cancelled黄不变，文本/布局/noticeId/正文净化/失败/取消逻辑不变。`qa_CLFViewRenderer` 增正文tone Muted断言（3 asserts）。
- **复测 smoke27**（`rich-typed-notice-tone-fix-smoke-20261216/typed-notice-title-green-body-muted.png`）：同颜色配置color=on、重建后真实subagent tonecheck Sleep1→TONE_OK。屏幕 `✓ 子任务结果 · tonecheck · 完成 · 2s · 7946 tok` 标题绿色，正文为灰/白非绿，不再整块继承；父done；/exit正常。目视开发者截图，不是像素工具测量。
- 旧smoke26截图不改写，作为修复前证据；修复后tiny Muted正文在NO_COLOR下仍同纯文本（auto测试/工程行为）。

## 三、自动与最终回归
环境 Windows VS18 Debug v0.13.1。
- `cmake --build build --config Debug`（相关 targets/clf_tui）exit0。
- `qa_CLFViewRenderer`：**10 tests / 180 asserts PASS**（Round48 177 +3 tone；Completed正文两行 Muted；纯文本tone测试）。
- `qa_CLFViewStore` **13/249**、`qa_CLFSubagentActivity` **5/123** PASS（不变）。
- 全量 `ctest --test-dir build -C Debug --output-on-failure -j6`：**84/84 passed，11.66s** exit0；`--version` v0.13.1。
- 本轮仅改 CLFSubagentNoticeView.cpp 一行tone+test；无接口/协议/行为状态机改动。

## 四、仍未证/边界
- 真机仅 Completed/autoWake on+off/color-on Success标题与Muted正文；Failed/Cancelled真机颜色、并发多通知顺序、自动重试/重复终态、resume只重放一次仍未真机。取消tap仅自动Manager测试；typed消息持久化历史重放仍依既有v3/后续，不宣称完整ACT/UI signoff。
- “正文继承绿”根因判断基于对照及修复结果；未深入终端渲染器/FTXUI内部栈，不写成已定位底层实现bug。没有像素级颜色数值断言，仅截图目视+tone纯测试。
- autoWake off pending交付由模型自然语言问答旁证（答出唯一标记），未抓线上 OpenAI请求体；既有代码未改，证据等级为真实集成冒烟。
- tap无独立cap压力；无正式UI-M/golden/90项整体回填；整体目标仍未完成。

## 五、下一步
尽可能补failed/cancelled/并发/重试/resume证据或V1 DiffCard/锚定；最终清点状态，不将未执行写PASS。
