# UI 界面信息显示优化 — Round54 综合盘点与剩余缺口（诚实验收基线）

- **日期**：2026-12-16（Round54/60）
- **代码/版本**：v0.13.1；HEAD `ce2cc5b`（文档）；最后代码/测试改动 `7b16113`（Round49 typed正文tone修复+断言）；Round50–53仅真机证据/文档。
- **结论**：**本段大幅推进了 V1 详情可读性与 V2 真实Activity/typed通知。整体目标仍未完成，goal active，不标complete、不写阶段PASS。** 详见各阶段报告与本文件清单。

## 一、Round54 新鲜实测（不是历史转抄）
- `git status -sb` clean；`master...origin/master` 同步（提交本文件/PROGRESS前）。
- `ctest --test-dir build -C Debug --output-on-failure -j6` → **84/84 passed，11.70s**，exit0；最近 build exit0。
- `bin/Debug/CLFCode.exe --version` → `v0.13.1`，exit0。
- `Get-Process -Name CLFCode` → 0；`%TEMP%/clf_ui_smoke*.json` → 0。
- 证据清点：`testCLFCode/ui_test/results/rich-*` **27目录、57张PNG**（均有README/报告线索）；全部为开发者CUA/自动冒烟，不是人工UI-M验收。

## 二、已真实交付（各条证据/边界以专题报告为准）

### V0 / V1 基础
- V0配置/策略（auto/rich/plain/legacy、color auto/always/never/NO_COLOR、activity_bar、verbose）：模板/README、自动决策；真机覆盖auto、always无NO_COLOR on、never、always+NO_COLOR抑制、activity_bar=false、verbose=true。
- V1-A ViewStore：身份/终态冻结/流式净化/CommandOutput；详情预算256KiB/块、8MiB/store、最旧淘汰/截断标；新detailLines同样受预算清空/幂等比较。
- V1-B Projector/ToolFacts：核心工具卡/摘要、execute_command stdout/stderr、read_file正文/范围/大小、写摘要+错误计数根因修复、web_fetch HTTP/body字节/flags、安全URL摘要、typed token事实仅Structure；详情内容均经净化。
- V1-C rich：真实交互TTY默认rich；Ctrl+O/verbose；颜色Success绿/ASCII fallback/NO_COLOR；有序CommandOutput；失败诊断去重；read_file `content(N行)`、execute_command stdout/stderr分区与短stdout去重；web_fetch `http N/body(bytes)`+原文（二进制省略、截断标注、不露headers/raw JSON）；写diff按后端预览样式 **Added绿/Removed红/context灰** 真实color-on小diff；typed通知正文显式Muted修复继承绿。

### V2 真实活动与完成通知（Round47–53重点）
- 用户在Round47明确批准只读补充；真实 `CLFAgentLoop→CLFSubagentManager.ProgressSink→不可变active-only快照→Hub→F2`，非fake。
- AgentLoop检查点Starting/WaitingModel/单工具ExecutingTool+0/1→1/1/正常收尾Finalizing；Manager白名单短名、steps校验、tokens恒-1；终态close/unmap迟到忽略。
- 真机NO_COLOR F2实际 `progcheck · 运行中 · 6s · 执行工具 execute_command · 第1轮 · 0/1步 · 最近活动5s前`；完成通知后F2空。
- §13.6 typed tap：Manager全终态独立queue→Repl rich UI泵drain→独立SubagentNotice（noticeId=taskId:终态枚举码、Store终态幂等、legacy rich抑制防双打、legacy/plain不动、autoWake off仍即时显示）。
- 真机typed三终态：
  - Completed：NO_COLOR autoWake on/off，color-on标题绿/正文灰；autoWake off后下一次真实用户输入父答出子代理唯一标记 `ALPHA_PENDING_731`（pending交付保留）。
  - Cancelled：color-on `/subagent kill <id>`→`⏹ 子任务结果 · cancelcheck · 已取消 · 29s` Warning黄+Muted`已取消(kill)`，无legacy重复/无父自动答复、活动条消失。
  - Failed：真实空回答→Manager判`子任务未产生最终回答`；NO_COLOR `[FAIL]…失败·1s`+诊断；color-on红`✗…失败·1s`+灰Muted诊断；无legacy重复。
- 多真实并发：Round52默认maxActive2两Completed同时active，ActivityBar真实2→1→0，typed按完成longone→shorttwo独立无重复；第一对quicksecond先完成先显示。Round53临时max_active4/autoWake off真机3条：
  - ActivityBar真实`子代理3`；F2同屏三行start升序各自真实progress：tripleA39s/tripleB22s/tripleC10s，各`执行工具 execute_command · 第1轮 · 0/1步 · 最近活动…`。
  - 完成后typed按实际完成 **tripleC(17s8188tok)→tripleA(46s8089tok)→tripleB(32s8097tok)**，正文不串、无重复/legacy，F2空/活动条消失、autoWake off父无自动新答复。

## 三、仍明确未完成/未签认（不得写PASS）
### V1
- 新plain行式renderer未另建（显式plain仍既有legacy路径）；未做plain/legacy的新自动化真机矩阵。
- 完整DiffCard未做：目前只是后端既有32行预览文本样式透传；无24/12/6/60阈值独立运算、head/tail折叠提示/逐hunk展开/导航/全局预算/专用复制去装饰/滚动锚定；无完整diff域事实；edit_file/删除/二进制/CRLF/大diff真机未覆盖。
- 详情仍非最终完整设计：其它工具/generic仍raw安全summary fallback；无专用输入分区/safeInput完整填充；m_factsComplete仍false；search_content/list_directory等stats未做；web_fetch headers/最终重定向URL/title/HTML转文本未做，失败状态不显示；真实大内容/UTF8/超限/复制按钮/锚定未测。
- typed warnings后端基本未填（仅fallback）；legacy全屏颜色、plain/非TTY/状态栏配色/主题与无障碍未验；No_COLOR仅关闭rich tone，FTXUI banner/状态栏仍有显式色已注。

### V2
- Progress：真实采集仅subagent AgentLoop；**BackgroundShell无progress**。多工具批次只有通用`执行工具`、无逐步name/step；仅单工具批次0/1→1/1。无运行中tokens（恒-1）、无百分比/ETA、无Queued/Finishing新映射。Starting/WaitingModel/Finalizing与completed1/1未真机截图，也无独立AgentLoop逐阶段序列单测（真实观测主要ExecutingTool+终态）。真实最多3条同时active；4条/真实8行溢出/50cap/长压力未真机（Panel纯单测10项8行溢出不冒充实机）。
- Typed通知：completed/failed/cancelled真机路径如上；Failed仅“空回答”原因，超时/Provider错误/spawn失败等未真机；取消仅color-on一条，多条混终态并发/自动重试重复/同终态重复/resume只重放一次/重连清除未真机；tap队列无独立大小cap压力；仅开发者截图非像素颜色测量；glyph跨终端未验；Rich下旧“下次输入提供”尾注被typed替代。legacy/plain旧通知回归由自动测试，不将新typed外观声称其适用。
- 历史 `qa_CLFAsyncTaskManager`旧AB-10偶发、`qa_CLFCuaWin32Windows` HT-02及Round44 `qa_CLFCuaWin32Process:507`外部cursor瞬态观察保留，均隔离/复跑通过，不掩盖；后续未见复现。

### 正式验证/验收
- 正式测试方案v1.0 **90项未整体执行/逐条回填**；当前自动targets84个全过不等于正式90项PASS。
- 无golden/快照、无人工UI-M签认；全部截图是开发者CUA冒烟。
- 不声称V1/V2/V3阶段验收完成或整体目标complete。

## 四、接手建议（Round55–60）
1. 先读 `PROGRESS.md` 顶部Round54及专题报告；别覆盖历史截图/失败记录。
2. 剩余时间可补关键边界（真实4/混终态/重试、或AgentLoop阶段自动测试），或直接做最终交接/验证；不要再把证据追加当新功能。
3. 若继续实现：优先完整DiffCard/复制锚定、BackgroundShell progress、多工具逐工具progress、其余工具facts/typed warnings/safeInput；这些规模均大于本轮小修，先遵循批准/评审门禁。
4. 最后轮不得调用goal complete除非整体目标实际达成；目前明确未达成。
