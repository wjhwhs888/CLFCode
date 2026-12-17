# UI 界面信息显示优化 — rich 主显示区思考行默认降噪、Ctrl+O/verbose按需展开（延长后连续第二批）

- **日期**：2026-12-16；v0.13.1；基线`288e281`（首批主显示降噪/安全标签）；用户重点：主显示区内容丰富度与降噪。
- **依据**：已批准设计§13 B8“thinking仅Ctrl+O/verbose展开（受现有思考内容开关/脱敏约束）；Ctrl+O更详细投影不造第二套块/重复内容”；默认L0降噪，L1审计丰富。此前真实smoke38默认主显示仍见灰色`Thought for… · 模型内部英文片段`噪声，且Ctrl+O不会自动展开思考。本轮补rich显示接线。
- **结论**：rich默认compact不再绘制思考摘要/推理行；Ctrl+O详细或ui.verbose=true自动显示并展开已有snapshot思考行；用户显式Ctrl+T在compact仍可显示。legacy非rich保持旧行为。真机确认默认见echo摘要+done而Ctrl+O见Echo详情+`Thought for18s…`摘要/下方4行展开指示。

## 一、生产改动（仅绘制可见性，不改推理/快照/落库/模型）
- `CLFTUI/CLFViewRenderer.hpp` 新增可单测纯策略：
  - `shouldRenderThinkingRows(richView,showThinking,auditView)` = `!richView || showThinking || auditView`。
  - `shouldExpandThinkingLines(showThinking,auditView)` = `showThinking || auditView`。
  - auditView=rich && (adapter detailed||verbose)。思考内容仍来自既有已脱敏snapshot（遵守现有thinking内容开关/净化）；不改模型推理或持久化。
- `CLFTUI/CLFViewTerminalAdapter.hpp` 新增只读 `isVerbose() const noexcept`（启动期bool不变，无锁）；已有`isDetailed()`仍线程安全锁保护。
- `CLFTUI/CLFReplView.cpp`（rich主显示渲染接线）：包含adapter/renderer头；在thinking rows段取`richView=m_viewAdapter!=nullptr`、`auditView=...`。仅当shouldRenderThinkingRows才绘制fold摘要及（若不活跃且shouldExpandThinkingLines）推理行。默认rich compact(showThinking=false,detailed=false,verbose=false)完全跳过思考行；Ctrl+O detailed或verbose=true渲染fold并自动逐行显示；Ctrl+T把m_showThinking置true在compact也显式可见并展开。非rich旧逻辑不变。
- 未改ViewStore/Projector块内容、无第二套块、无重复输出；与首批m_compactHidden规则独立叠加。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（新增第12测试） | **12 tests / 210 asserts PASS**（首批后11/200；+1/+10） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，12.13s** exit0 |
| `CLFCode.exe --version` | v0.13.1 exit0 |

策略断言：legacy rich=false始终可显示且expand仅showThinking；rich compact(false,false,false)隐藏；显式Ctrl+T(true,false)可见并expand；audit=true(detailed或verbose)隐藏条件不成立且expand=true。原有Renderer/Store等回归通过。

## 三、真实rich smoke40（开发者非正式）
- 默认本地配置rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。首问鸡兔同笼让模型逐步推理；模型把推理步骤写在最终答复正文（属于最终答案，不隐藏）。随后真实请求只调用echo(`QUIET_THOUGHT_OK`)后只答done。
- `default-hides-thought-and-tool-detail.png`：echo回合默认主显示只见 `[OK] echo QUIET_THOUGHT_OK`、`done`；没有灰色`Thought for18s…`思考噪声，也无`Echo: {"message":...}`明细。
- `ctrl-o-shows-tool-detail-and-thought.png`：Ctrl+O后同屏见`[OK] echo QUIET_THOUGHT_OK`+`Echo: {"message":"QUIET_THOUGHT_OK"}`+done，并出现 `Thought for18s · The user asks to call echo once... (ctrl+t展开)`及`↓4 lines below`，实际证明存在独立reasoning且审计层可展开看到；默认compact只是未绘制。
- `/exit`正常回PowerShell、窗口F4关闭、进程0。证据 `testCLFCode/ui_test/results/rich-quiet-thought-smoke-20261216/`（README+2png）。先前简单问题未产生reasoning的探索图已弃用删除，不计证据。

## 四、边界
- 真机证明默认隐藏实际存在的思考行、Ctrl+O显示思考摘要与展开态；未逐行截图全部推理行/未真机Ctrl+T显式展开/未真机verbose=true，策略单测覆盖；非rich legacy保留旧UI行为。
- 模型写进最终答复正文的推理不裁剪（不能篡改回答）；这是内容层，不是思考显示噪声控制范围。
- 整体目标仍未完成，不写阶段PASS；后续继续主显示信息丰富度/降噪，同时保留按需详情与数据脱敏。
