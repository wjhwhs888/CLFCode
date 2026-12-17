# rich 统一diff红绿整行样式 smoke50（确认参考图后第二阶段，color-on）

- **触发**：用户确认 `.dsh/plans/test/screen/预期显示样式与格式.png` 为目标参考，接受“把diff改成图中那种整行红绿、−/＋前缀的展示”的建议。第一阶段已交付主命令/绿色结果/浅色摘要；本轮把diff摘要贴近参考图。
- **构建**：v0.13.1，基线`1526c98` + 本轮Renderer diffDisplayLine生产改动；VS18 Debug全量构建/84 targets通过。启动进程移除继承NO_COLOR取得color-on；无临时配置。临时未跟踪`ui-diff-style-smoke.txt`（alpha/beta/gamma）用于真实edit_file，退出确认进程0后已删。

## 真实观察
- 模型按请求只调用一次edit_file(path ui-diff-style-smoke.txt, old_string beta→new_string BETA)，文件实际alpha/BETA/gamma，最终只答edited。
- `compact-three-level-unified-plus-minus-diff.png`：默认rich color-on，未按Ctrl+O/verbose实际显示：
  ```
  ⚙edit_file ui-diff-style-smoke.txt                     ← 明亮中性主命令/动作
  ✓ edit_file ui-diff-style-smoke.txt · +1 -1 · 1 hunk  ← 绿色结果行
      @@ -1 +1 @@                                      ← 灰hunk定位
      alpha                                             ← 灰上下文，无行号
    + BETA                                              ← 整行绿色新增，无数字行号
    - beta                                              ← 整行红色删除，无数字行号
  edited
  ```
  比旧`2 + BETA`带行号预览更接近参考图统一diff：`+`新增整行绿、`-`删除整行红、上下文/hunk为Muted灰，保留目的hunk定位。像素采样该真机图主要前景：动作(204,204,204)中性亮灰、结果绿(19,161,14)、新增+ BETA绿(19,161,14)、删除行红(197,15,31)、上下文/摘要灰(118,118,118)。`+ BETA`与`- beta`先后顺序由后端预览原有Add/Remove顺序决定，不重新排序；同行号消失≠丢内容，原文/copyText保留。
- `ctrl-o-diff-audit-summary-and-thought.png`：Ctrl+O详细同卡仍三层动作/绿色结果，再灰`⎿ +1 -1 in1 hunk`审计摘要、hunk/上下文、绿`+ BETA`/红`- beta`、edited和思考摘要；样式一致且没有重复两份diff。`/exit`正常回PowerShell、进程0；仅关闭自建窗口，无关harness窗口未触碰。

## 边界
- 真机只写操作edit_file小修改(+1/-1/1hunk)、color-on、完整预览/默认&detailed；上下文/新增/删除多行组合、多hunk、纯新建、其他diff、灰tone在NO_COLOR/verbose由自动覆盖。像素带采样用于主要前景色佐证，不含正式像素级视觉签认。
- 仅显示层格式转换：后端m_detailLines/copyText原带行号文本不改，复制载荷仍原文；Renderer对含Added/Removed的m_detailLines启用diffDisplayLine，todo人话m_detailLines不含Added/Removed不受影响；无行号的合成文本保持原样。仍不是完整DiffCard>24折叠/hunk导航/60行预算/锚定。
- 无正式UI-M/golden/90项回填/阶段PASS；历史非UI间歇观察保留；整体未完成active。
