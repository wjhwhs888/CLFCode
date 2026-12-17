# 主显示区内容丰富度与降噪真机 smoke38（Round81/用户延长后首批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`36ec549` docs/`9f5beb6` code基线+本轮主显示降噪生产改动（CLFViewBlock.m_compactHidden/Renderer隐藏成功内部簿记/Projector标记/sameBlock；makeInvocationMeta安全目标）；VS18 Debug全量构建/84 targets通过。
- **环境**：默认本地rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；无临时配置；WT smoke38 displaynoise。

## 真实观察
1. `default-todo-bookkeeping-hidden.png`：真实模型按请求调用一次`todo_write`（2项，一项in_progress一项pending），然后最终答复「主显示区应安静。」。默认rich主显示区：用户请求→最终答复，**没有 `✓ todo_write` 工具行/原始todos JSON噪声**；底部任务清单仍实际显示 `任务清单 0/2` +两事项（业务状态保留，未吞掉）。
2. `ctrl-o-detailed-bookkeeping-auditable.png`：按Ctrl+O切详细transcript后，实际出现 `[OK] todo_write`及保留的handler返回JSON（成功簿记内容仍可审计）；随后Ctrl+O返回紧凑，继续下一条真实subagent调用正常。即“默认降噪，详细保留丰富度”而非删除数据。
3. `subagent-safe-label-no-raw-json.png`：真实父只调用一次subagent（name labelcheck、description `检查展示降噪`、prompt让子代echo LABEL_OK后简短总结）。默认主显示实际工具卡 **`[OK] subagent 检查展示降噪`**——只显示description短标签，不再像旧真机那样显示 `{"description":...,"prompt":...` 原始JSON/整段prompt。完成 typed `[OK] 子任务结果 · 检查展示降噪 · 完成 · 1s · 7894 tok`+结果正文；父说明后退出正常。/exit回PowerShell、窗口关、进程0。

## 边界/告警
- 真机验证成功todo_write默认隐藏、Ctrl+O可见；`compress_context`成功同规则仅自动（真实模型本次未被要求压缩）。失败/取消/不确定不隐藏仅自动测试；尚未真机触发失败todo_write。
- Ctrl+O详细里todo_write仍显示handler原始JSON作审计原文（丰富度/保真，不是默认噪声）；未做人机友好的详细todos渲染。
- subagent新标题只自动+真机description路径；缺description只显示工具名、不露prompt由自动覆盖。子代摘要/父代理autoWake正文仍有语义重复（模型自身措辞/行为），本轮未改模型提示词或通知正文。
- 默认thinking一行仍显示（Round历史Ctrl+T设计），无新配置项；无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
