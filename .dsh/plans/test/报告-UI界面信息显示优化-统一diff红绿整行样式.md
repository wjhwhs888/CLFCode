# UI 界面信息显示优化 — 用户参考图第二阶段：整行红绿无行号噪声的 `+`/`-` diff 摘要

> **后续撤回（2026-12-17）**：用户明确“diff显示，按原先显示行数处理，行号不要去掉，还原回去”。生产已撤回本报告的无行号显示变换，恢复原先带数字行号预览并保留红绿tone；本报告仅作历史证据，不再代表当前行为。详见 `报告-UI界面信息显示优化-用户三项修订与输入框软换行.md`。

- **日期**：2026-12-17；v0.13.1；基线`1526c98`；用户确认预期样式参考并接受“整行红绿、−/＋前缀展示”的建议。
- **关系**：在已交付三层层级工具卡后细调浅色摘要中的diff呈现；不改变后端diff事实、安全净化、预算/回落/DiffCard算法，不改m_copyText/复制载荷/legacy/plain。

## 一、生产改动（Renderer显示层）
`CLFTUI/CLFViewRenderer.cpp` 新增匿名 `diffDisplayLine(raw,tone)` / `hasDiffLineTones(lines)`：
- 后端预览的变更行带行号，例如`    2 + BETA`（tone Added）/`    2 - beta`（Removed）。显示层识别“前导空白+数字+空白+ +/- 标记”，改为常规统一diff行：
  - Added → `+ BETA`，整行Added绿；
  - Removed → `- beta`，整行Removed红；
  - Context（后端的`    1   alpha`）→ `  alpha`，Muted灰，无行号噪声；
  - hunk头`  @@ -1 +1 @@`、省略标记保持原样；无数字行号的合成/旧预览文本保持原样，不破坏。
- 默认compact小diff分支：仍只对Projector认证complete≤24高信号小diff启用，仍跳过重复灰统计摘要；逐行以diffDisplayLine显示，保持原有`  `前缀/宽度/tone。标题/动作/摘要状态逻辑不动。
- detailed/verbose m_detailLines分支：仅当行集含Added或Removed语义行时启用同格式（写操作diff）；todo_write人话清单（Success/Warning/Muted无Added/Removed）不套用；原始copyText/m_detailLines后端带行号文本不改，纯文本复制仍原文。
- 不重新diff/reread/排序：Add/Remove顺序仍后端现有预览顺序；无行号噪声仅显示层改善。仍非完整DiffCard；>24折叠/hunk导航/60行预算/锚定未做。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（新增第21测试，旧tone/合成预览断言保持通过） | **21 tests / 416 asserts PASS**（上批20/394；+1/+22） |
| `qa_CLFViewTerminalAdapter.exe` / `qa_CLFUiProjector.exe` | 8/101、17/497 PASS无回归 |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.84s** exit0；v0.13.1 |

断言摘要：构造后端样式m_detailLines包含summary/hunk/context/Added `"    2 + BETA"`/Removed `"    2 - beta"`，m_compactDetailVisible=true。detailed与verbose均实际得到`  + BETA` tone Added、`  - beta` tone Removed、`    alpha` Muted灰，hunk `@@ -1 +1 @@`保留；无`2 + BETA`/`2 - beta`数字前缀噪声。compact有动作Normal、绿色结果行、绿`+ BETA`/红`- beta`，无重复灰统计摘要`+1 -1 in1 hunk`。块copyText仍精确包含原始`"    2 + BETA"`，证明仅显示变换未改原文。原todo人话/命令摘要/旧合成diff/所有其它tests全部通过。

## 三、真实color-on smoke50（开发者CUA，非正式）
- 启动移除NO_COLOR，无临时配置；真实edit_file临时`ui-diff-style-smoke.txt` alpha/beta/gamma→beta改BETA，文件实际alpha/BETA/gamma，模型final edited；退出进程0后临时文件已删除。
- compact截图 `rich-colored-diff-style-smoke-20261217/compact-three-level-unified-plus-minus-diff.png`实际：
  `⚙edit_file ui-diff-style-smoke.txt`（亮中性）→绿色`✓ edit_file … +1 -1 ·1 hunk`→灰`@@ -1 +1 @@`/`alpha`→绿色`+ BETA`→红色`- beta`→edited。像素主要前景采样动作(204,204,204)、结果绿(19,161,14)、新增绿(19,161,14)、删除红(197,15,31)、灰上下文(118,118,118)。
- Ctrl+O截图 `ctrl-o-diff-audit-summary-and-thought.png`：同卡灰审计摘要、hunk/context、绿加红删、edited与思考摘要；无第二份diff；样式与compact一致。退出正常回PowerShell/CLFCode进程0；只关自建窗口，无关harness终端未碰。
- 证据目录README+2PNG；用户提供两张参考图未修改/未提交。

## 四、边界
- 真机仅小edit_file +1/-1/1hunk color-on完整预览；更多上下文/多行改动/多hunk/新建/无AddedRemoved/NO_COLOR/verbose等由自动和旧证据，不称全工具真机色像素验收。像素采样仅主前景佐证，不是人工UI-M。
- 未实现参考图全部（无JSON语法色、未对其它工具扩展多行浅摘要等）；diff>24完整DiffCard仍未做。三类非UI间歇观察保留；正式90项/golden/人工UI-M未完成，不写阶段PASS或complete。
