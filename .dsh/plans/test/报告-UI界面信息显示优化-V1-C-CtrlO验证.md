# UI 界面信息显示优化 — V1-C Ctrl+O 全局详细视图（第一版）验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `f25fca7`（V1-C rich 接线 + 混排修正）
- **依据**：设计 v1.2 §3.3/§3.5/§13.7（`Ctrl+O` 切整个 transcript 的 compact/detailed 投影，同一 store 不建第二套块；确认栏激活时确认键优先；输入文字/忙时仍为控件；plain/legacy no-op）；测试 v1.0 UI-DET-01 等的控件/投影部分
- **状态**：**Ctrl+O 全局 detailed 投影第一版已接线并通过自动测试 + 真实 TTY CUA 冒烟（切详细→再切回 compact）。** 只是最小可用的投影切换，不是完整详情视图；不宣称 UI-DET/V1 阶段验收。

## 一、实现

- `CLFViewTerminalAdapter`：
  - 新增 `m_detailed=false`、`toggleDetailed()`（返回切换后状态）、`setDetailed(bool)`、`isDetailed()`；均在既有 mutex 下与 bus onEvent 串行。
  - `rerenderLocked()` 的 `options.m_detailed = m_detailed`；仍从**同一个 `CLFViewStore`** 渲染，不新建 store/块、不改 `store.revision()`。
  - 切换后整份 view 转录层重渲染；detailed 下 `CLFViewRenderer` 按宽度硬换行并在非 User/Assistant 块下显示已净化 `m_copyText`（Muted、缩进两格）；切回 compact 恢复截断摘要。
- `CLFRepl`：新增公有 `bool toggleDetailedView()`——仅 `m_viewAdapter` 存在（rich 且真实 CLFTerminal）时切换并返回 true；legacy/plain 返回 false。
- `CLFInputHandler`：在确认栏分支（F12/Esc/Ctrl+C/确认键先处理）与拖选态分支（拖选优先原语义）之后、Ctrl+T/Ctrl+N/输入字符路由之前处理 `ftxui::Event::CtrlO`：
  - rich：`m_repl.toggleDetailedView()` 返回 true → 消费事件，不插字符、不清输入、不取消回合、不触发确认；busy/流式时 handler 仍可达（无 busy 门禁）。
  - legacy/plain：返回 false 放行原路径（无新行为）。
- `CLFCommands` `/help` 快捷键新增一行：`详情 ctrl+o（rich 视图切换紧凑/详细 transcript）`。
- 未改 store/projector/块数据模型；未新增详情保留字段；未改 legacy adapter。

## 二、自动验证

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 接线测试（扩写） | `.\bin\Debug\qa_CLFViewTerminalAdapter.exe` | **PASS — 5 tests / 56 asserts**，exit 0（原 4/36） |
| 输入渲染回归 | `.\bin\Debug\qa_CLFInputRender.exe` | PASS — 3 tests / 7 asserts，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **79/79 passed，11.83s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增自动用例（`qa_CLFViewTerminalAdapter`）：1000+ 字符助手全文（尾部 `ZZZTAIL`）—
- compact：2 行，长尾被截断不可见；store 块数=2、revision 记录。
- `toggleDetailed()` 返回 true，`isDetailed()` true；detailed 行数多于 compact，`ZZZTAIL` 与 `AAAAA` 均可见（硬换行不丢内容）；**store 块数/revision 不变**（同 store，无第二套块）。
- 再切回：返回 false、isDetailed false，view 行集合与初始 compact 完全一致；store 仍不变。
- detailed 状态下新事件（新 TurnStarted）仍按 detailed 重渲染（状态保持）；`setDetailed(false)` 恢复 compact 且行数=旧 compact+1。

## 三、真实 TTY 第三次 CUA 冒烟（开发者，非正式 UI-M）

- 新窗口 `CLFCode UI smoke3`，pwsh 启动 `bin\Debug\CLFCode.exe`；NO_COLOR 非空→`render_mode=rich color=off`（ASCII fallback）；local `deepseek-flash`。
- 单轮 `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` 完成后：compact 显示 `> …`、`[OK] read_file VERSION:1-1 · 1 行 · 9 B`、`v0.13.1`（截图哈希 `805b1441…`）。
- **按 Ctrl+O**：`testCLFCode/ui_test/results/rich-smoke-20261216/ctrl-o-detailed.png`——工具卡下出现缩进 Muted 的 copyText 行 `{"content":"v0.13.1\n","success":true}`；块未重复，User/最终回答仍同一顺序。
- **再按 Ctrl+O**：`ctrl-o-compact-restored.png`——恢复 compact；截图内容哈希与切换前相同（`805b1441…`），无重复/残留。
- `/exit` 退出正常；窗口关闭。

## 四、未做 / 偏差（不宣称）

- **详情仍是第一版最小实现**：detailed 仅由 `CLFViewRenderer` 的既有文字布局产生——工具 copyText 目前是原始 summary JSON（如 `{"content":"v0.13.1\n","success":true}`），不是设计要求的“完整安全 input / stdout / stderr 分区、文件引用内容、搜索命中、完整 diff”美化详情；没有输入/输出标签、复制专用 copyText、truncated 标记、256KiB/块或 8MiB/store 详情保留预算/淘汰。
- **未实现滚动锚定**：Ctrl+O 切换后整份重渲染，未保存/恢复 compact 锚块 ID+块内偏移；本次只验证同内容切回截图相同。流式中切换、详情滚动位置另记未验证。
- 未实现 `ui.verbose` 实时内联（配置已解析但未接入渲染）；未实测 busy/流式时按 Ctrl+O、输入框有文本时按 Ctrl+O 的真实终端效果（代码放置位置满足不插字，但无自动合成按键用例）；确认栏期间未手动实测 Ctrl+O 被拦截（逻辑在 confirm 分支内，CtrlO 未到达）。
- 颜色路径仍未实测（NO_COLOR=1）；plain renderer/非 TTY 未接；其他工具 stats、write diff facts、typed warnings、safeInput、DiffCard、Activity、通知类型化渲染未做。
- 无正式 UI-DET/人工 UI-M 签认；90 项正式测试未整体回填 PASS。

## 五、下一步

完善详情内容与上限/复制、滚动锚定；`ui.verbose`；颜色路径实测；plain renderer/非 TTY；DiffCard/Activity 与其余工具 facts。
