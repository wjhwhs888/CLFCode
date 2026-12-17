# rich 默认主显示区小diff高信号默认可见 smoke41（延长后连续第三批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`7558615` HEAD + 本轮小diff默认可见生产改动；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。
- **临时文件**：在仓库根创建未跟踪 `ui-small-diff-smoke.txt`，内容 `alpha\nbeta\ngamma\n`；仅用于真实edit_file预览，退出并确认CLFCode进程0后已删除，工作树无该临时文件。

## 真实观察
1. 真实用户请求模型**只调用一次edit_file**：path `ui-small-diff-smoke.txt`，old_string `beta`→new_string `BETA`；不要write_file/其他文件；完成只回复edited。文件实际内容变为alpha/BETA/gamma。
2. `default-small-edit-diff-visible.png`：**默认rich、verbose off、未按Ctrl+O**，主显示区实际：
   ```
   [OK] edit_file ui-small-diff-smoke.txt · +1 -1 · 1 hunk
     @@ -1 +1 @@
       1   alpha
       2 + BETA
       2 - beta
   edited
   ```
   即小diff高信号直接可见：hunk与上下文、绿色新增语义行`+ BETA`/红色删除语义行`− beta`（本图NO_COLOR显示为普通文字，tone由自动测试断言）；统计灰摘要`⎿ +1 -1 in1 hunk`因与标题重复在默认不重复显示；没有raw handler JSON；最终答复edited仍清楚。这提高主显示内容丰富度，不再让日常用户必须Ctrl+O才看到改了什么。
3. `ctrl-o-same-diff-with-audit-summary-and-thought.png`：按Ctrl+O后同一工具卡保留原diff，并额外有`⎿ +1 -1 in1 hunk`灰色审计摘要及此前已隐藏的`Thought for31s…`（连续第二批的按需丰富）；diff行没有双份重复。随后`/exit`正常回PowerShell、窗口F4关闭、进程0。

## 边界
- 真机只普通小edit_file（+1/-1、1hunk、完整预览、≤24、NO_COLOR）；实际颜色在既有diff tone自动+旧真机verbose证据，本轮默认NO_COLOR未目视颜色。新增/删除数量更多但≤24、write_file新建、hunk上下文截尾等未真机分别验证。
- 后端预览仅32条上限：若预览漏掉任一改动、styles未对齐、后端截断或总改动>24，Projector不设置默认compact详情，仅标题统计（自动覆盖）；>24的head12/tail6折叠/hunk导航仍**未做**，不是完整DiffCard。Ctrl+O/verbose原有详情显示未改。
- 临时文件已清理；无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
