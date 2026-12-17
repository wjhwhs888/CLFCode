# UI 界面信息显示优化 — rich 默认主显示小diff高信号可见（延长后连续第三批）

- **日期**：2026-12-16；v0.13.1；基线`7558615`；用户重点：主显示区内容丰富度与降噪。
- **依据**：已批准设计§3.2/§3.3/§3.5 L0：小diff是高信号例外，默认compact保持可见；非diff仅摘要，详情按需。此前生产只在Ctrl+O/verbose显示diff行，默认只标题+增删统计，用户日常看不到具体改了什么。本轮补默认小diff可见，同时严格门控避免大/不完整diff刷屏或误报完整。
- **结论**：成功写操作且后端完整计数、样式对齐、总+/-改动>0且≤24、预览已含全部改动时，Projector标记`m_compactDetailVisible=true`；Renderer默认compact直接绘制这些改动/上下文语义行，并省与标题重复的灰统计摘要。大diff>24/后端截断/预览漏任一改动/styles缺失不开启，仅标题统计；Ctrl+O/verbose原详情审计保持。真机默认rich edit_file(+1/-1)直接看到hunk/上下文/+BETA/−beta。

## 一、生产改动
- `CLFView/CLFViewTypes.hpp` `CLFViewBlock`追加 `bool m_compactDetailVisible=false`（默认false，仅高信号完整小diff由Projector认证）。
- `CLFView/CLFUiProjector.cpp` 成功写diff构建m_detailLines时同时计数previewAdded/previewRemoved；b.m_compactDetailVisible = `!meta.m_diffTruncated && stylesAligned && added>=0 && removed>=0 && totalChanged>0 && totalChanged<=CLFUiLimits::kDiffFullMaxChanged(24) && previewAdded==meta.m_diffAdded && previewRemoved==meta.m_diffRemoved`。
  - 复用后端实际diff统计/样式与安全预览，不重新diff/reread；raw JSON不进compact。
  - 完整小diff要求全部变更行在预览中（防后端32条预览截尾导致只显示部分却冒充完整）；>24暂不开默认渲染（head12/tail6/hunk折叠还没做，不虚报DiffCard完成）。
- `CLFTUI/CLFViewStore.cpp` sameBlock纳入新bool；超单块/store预算清空m_detailLines时同步置false，防越预算显示。
- `CLFTUI/CLFViewRenderer.cpp` 默认compact分支：仅当`!detailed&&!verbose && m_compactDetailVisible && kind==ToolInvocation`遍历m_detailLines；沿用appendStyled compact单行宽度截断与语义tone（Added/Removed/Context）。跳过灰色统计摘要行（首非空白为`⎿ +…`，标题已有+N -N/hunk统计）以降重复噪声；保留hunk头、上下文、+/−行。Ctrl+O/verbose走原详情分支不追加第二份compact diff。
- 未改后端diff算法/模型输出/工具行为/复制载荷；不是完整DiffCard（>24折叠/hunk导航/展开按钮/全局60行预算/锚定未做）。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0（生产后全构建；随后测试目标重建） |
| `qa_CLFViewRenderer.exe`（更新旧compact预期+新增边界测试） | **13 tests / 240 asserts PASS**（原12/210；+1/+30） |
| `qa_CLFViewStore.exe` / `qa_CLFUiProjector.exe` | 13/249、17/491 PASS（无回归；预算/结构兼容） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.60s** exit0 |
| `CLFCode.exe --version` | v0.13.1 exit0 |

断言摘要：
- 既有diff场景（+1/-1/1hunk，styles{3,1,2,3}）更新为设计新预期：flag=true；compact实际出现`+added line` tone Added、`-removed line` tone Removed、`context line` tone Muted；compact不含重复灰摘要`in1 hunk`/raw JSON；detailed/verbose仍含所有原行及摘要，tone正确，无raw JSON。
- 新边界测试：added25/removed0→flag=false，compact不含`+added-0`但标题含`+25 -0`统计，detailed仍显示第25行；总报5新增但预览只1→flag=false且compact不显示`+only-first`；truncated=true→false且compact不显示、detailed可见；styles缺失→false不凭Muted冒充完整。覆盖>24、漏改动、截断、样式未对齐四防线。

## 三、真实rich CUA smoke41（开发者非正式）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置；仓库根临时未跟踪`ui-small-diff-smoke.txt`内容alpha/beta/gamma，仅验证后已删、进程0。
- 真实模型只调用一次`edit_file(path ui-small-diff-smoke.txt, old_string beta,new_string BETA)`→文件实际alpha/BETA/gamma；**默认主显示** `default-small-edit-diff-visible.png`实际：
  ```
  [OK] edit_file ui-small-diff-smoke.txt · +1 -1 · 1 hunk
    @@ -1 +1 @@
      1   alpha
      2 + BETA
      2 - beta
  edited
  ```
  即不按Ctrl+O/不开verbose就看到小diff hunk/上下文/+/−改动；未重复灰统计摘要/raw JSON。NO_COLOR图不显颜色，tone语义由自动断言+既有color-off/on证据支撑。
- Ctrl+O `ctrl-o-same-diff-with-audit-summary-and-thought.png`同卡多出灰审计摘要`⎿ +1 -1 in1 hunk`及隐藏思考摘要（连续第二批），diff无重复；/exit正常回PowerShell、窗口关、进程0。证据 `testCLFCode/ui_test/results/rich-small-diff-default-smoke-20261216/`（README+2png）。

## 四、边界/后续
- 真机仅普通小edit_file(+1/-1/1hunk/完整)；多hunk≤24、新文件、增删较多≤24、上下文预览截断、颜色默认NO_COLOR未逐一真机，自动覆盖门控边界。>24默认只标题计数，不存在head12/tail6/折叠提示/hunk导航/展开/完整全局预算/专用复制/滚动锚定——仍是未完成DiffCard范围。
- 默认compact只文本tone由Renderer，NO_COLOR无色不靠色表达(+/-文字)；无正式UI-M/golden/90项整体回填/阶段PASS。整体目标仍未完成active。
