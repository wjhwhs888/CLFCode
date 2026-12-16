# UI 界面信息显示优化 — Round40 最终交接（目标未完成，不标 complete）

- **日期**：2026-12-16
- **版本/基线**：v0.13.1；HEAD `f1e542f`；`master` == `origin/master`
- **授权范围**：设计 v1.2 / 测试 v1.0 UI 线，v0.13.1 阶段边界；本段 40 轮（实际功能在 Round8–38 分小批提交）
- **最终结论**：**目标未完成。** rich 新终端视图已在交互 TTY 默认路线真实可见并由多轮开发者 CUA 验证；真实 Subagent+Background ActivitySource/ActivityBar/F2/`/tasks` 等也已生效。但设计/测试的完整范围远未全部实现/签认，尤其 plain、完整 DiffCard、详情分区/锚定、progress observer/typed notice tap、正式 90 项与人工 UI-M 未做。按“不把未执行/人工项写成 PASS”的要求，**不将 goal 标 complete；保持 active**。无基础设施阻断；是剩余范围未做完。

## 一、最终验证基线（Round40 实测）

- `git status -sb`：`## master...origin/master`（0 ahead / 0 behind），工作区干净。
- `ctest --test-dir build -C Debug --output-on-failure -j6`：**84/84 passed，12.10s**，exit0。
- `bin/Debug/CLFCode.exe --version`：`v0.13.1`，exit0。
- `Get-Process -Name CLFCode`：0（无遗留冒烟进程）。
- 最近代码/测试提交 `e142478`（/help 快捷键断言）；随后提交均为证据/文档/配置说明。HEAD前一条 `c9e5b90` Round37 核对，随后本轮仅文档。
- 完整阶段矩阵：`.dsh/plans/test/报告-UI界面信息显示优化-阶段状态对照.md`（Round36刷新/Round37核对）。

## 二、已交付（有自动测试 + 如有真机均开发者 CUA 冒烟；不是阶段 PASS）

1. **V0/V1-A**：CLFUiConfig/UiPolicy、CLFView 合同、纯状态机 CLFViewStore（身份/终态冻结/流式净化）；config 模板 + README ui 节。
2. **V1-B**：Projector（User/Assistant/Tool/TurnError/瞬态/工具事实）；execute_command/read_file 正式摘要；写操作 diff 计数/截断/preview facts；web_fetch status/实际接收 body bytes/flags/safeTarget URL；CLFDiff 尾换行幽灵行根因修复。
3. **V1-C**：CLFViewRenderer、CLFViewTerminalAdapter→CLFTerminal view 层→真实 TTY rich；“auto→rich”交互默认生效；legacy suppress；finishProgress legacy 摘要混排修复；Ctrl+O 同 store compact/detailed 第一版；ui.verbose 内联原始安全 summary；颜色 auto/always/never/NO_COLOR 边界（Success绿）；`/help` Ctrl+O/F2提示；命令响应捕获为有序 CommandOutput 块修复 transcript 上方错位；详情 256KiB/块 & 8MiB/store 预算/最旧淘汰/截断 mark（仅 ToolInvocation.copyText）。
4. **V2a Activity**：CLFTypes/CLFActivity §13.5 冻结合同；CLFActivityHub（epoch/revision 接受规则、dirty/锁外 notifier、pump）；CLFActivityText 词表/短标签/tokens/elapsed/age；CLFActivityPanel 排序/8行/溢出；真实 CLFSubagentManager 与 CLFBackgroundShellManager ActivitySource（原子 active-only 快照、epoch/revision、终态移除）；CLFRepl 两源注册/Hub dirty→PostEvent→UI线程pump；ActivityBar `⚡ 子代理 N · 后台任务 M F2查看`；F2 空/active 面板；`/tasks` 只读同投影；activity_bar=false 仅隐藏摘要条；真实混合 1 子代理+1 后台真计数/F2 两行升序/子代理先完成后台1→全空。
5. **证据**：`testCLFCode/ui_test/results/rich-*` 14 个目录、35 PNG + README（均为开发者 CUA 冒烟，含修复前/后对比、color、verbose、help、tasks、mixed）；各阶段报告 `.dsh/plans/test/报告-UI界面信息显示优化-*.md`；`PROGRESS.md` 与 `.dsh/plans/README.md` 持续同步。历史观察项：qa_CLFAsyncTaskManager AB-10 旧偶发复跑通过；qa_CLFCuaWin32Windows HT-02 曾 Round16 全量首跑失败一次、隔离/复跑通过，后续未复现。

## 三、明确未完成（后续接手优先顺序）

### P0/V1
- **plain renderer 未接**：`render_mode=plain` / `--plain` 仍走 legacy TUI（非TTY one-shot 不受影响）；无真正行式 plain 输出。
- **详情未分区**：Ctrl+O/verbose 仍原始安全 summary JSON / 旧写预览文本；未显示 stdout/stderr/file excerpt/diff 的最终分区、labels、专用 copyText 去装饰、复制；`m_safeInput` 未填；`m_factsComplete` 未置真。
- **DiffCard 完整版未做**：仅 compact `+A -R · N hunk(s)` 与实际预览文本；无 24/12/6/60 阈值折叠、逐hunk展开、Added绿/Removed红、完整复制；diff 仅来自旧预览、非完整域 diff；edit/delete/rename/binary/CRLF/大diff真机边界未测。
- **其余 facts**：search_content/list_directory/web 之外其他工具 stats；typed warnings 后端未填充（新视图仅 fallback）；web_fetch 失败 HTTP 状态（success=false 不填）、重定向最终 URL/Content-Type/标题/响应片段未做/未测；持续内存窗口按需渲染未做。

### P0/V2
- **Progress observer 未接**：`CLFActivityProgress` 仅合同/纯词表；Manager 快照 progress=nullopt，无 phase/currentStep/iteration/steps/tokens/lastActivityAtMs 真实采集，不显示百分比/ETA/步数；Queued/Finishing 未映射（统一 Running），无真实 PRG 整条。
- **Typed notification tap 未做**：SubagentNotice/noticeId 未由 Manager 类型化源接管，完成通知仍既有 emitContent/wake 路径，无 ACT-09/11 签名/截断/去重/autoWake on/off 真机覆盖；无 ACT-10 压力/析构晚到晚通知验证。
- **多active/边界**：实机最多 1 子代理+1 后台两行 Running；未真机 >2、跨状态排序、8行溢出、50上限、取消/退出 UI 即时清除；`/tasks` 非自动刷新；命令响应仅真机测 /tasks /exit /help，其它命令通用路径与自动 tests；F2 与 Ctrl+O/确认/F12 同按、输入中/拖选时 F2、`/help` 滚到快捷键段视觉、legacy/plain/color always 非TTY/--no-color CLI、activity_bar=false 下 /tasks+后台 mixed 未逐一真机。
- 颜色仅 Success 绿真测；Warning黄/Error红/Muted灰逐色/主题/浅深对比度无障碍未测；`never`/color off 仅关 rich tone，既有 FTXUI banner/状态栏仍显式着色（非整屏单色已注 README）。

### 正式验证/签认
- 测试 v1.0 的 **90 项未整体执行/回填**；本段仅落地新增/扩展自动 targets 至全量 **84/84**，不是 90 项正式验收。
- 无 golden/快照测试、无人工 UI-M 签认；所有截图均为开发者 CUA 冒烟。
- 不声称 V1/V2/V3 阶段完成或整体目标完成。

## 四、接手入口
- 先读 `PROGRESS.md` 顶部 “Round40…”、`.dsh/plans/README.md`、本报告与 `报告-UI界面信息显示优化-阶段状态对照.md`。
- 复跑：`cmake --build build --config Debug -j6`；`ctest --test-dir build -C Debug --output-on-failure -j6`。
- 实现入口：`src/CLFTUI/CLFRepl.cpp`/`CLFReplView.cpp`/`CLFViewRenderer.*`；`src/CLFView/CLFActivity*`；`src/CLFCore/CLFSubagentManager.*`/`CLFBackgroundShellManager.*`；`src/main.cpp` uiResolution/config传递。
- 不删除/重写既有证据截图；新修复若改观感另存新目录并更新报告；历史失败样例保留。
- **Goal：active（roundsStarted=40/max40），未标 complete。** 是否延长/收口由用户/调度决定；若继续，按上列 P0/V1、P0/V2、正式签认推进。
