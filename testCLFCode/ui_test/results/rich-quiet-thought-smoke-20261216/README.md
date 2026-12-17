# rich 主显示区思考行默认降噪、Ctrl+O按需展开 smoke40（延长后连续第二批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`288e281` HEAD + 本轮思考可见性生产改动（§13 B8）；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。
- **探索记录**：先前smoke39简单问答未产生独立reasoning内容（截图无思考行，不能算隐藏证据），已弃用/删除，不列入证据。

## 真实smoke40
1. 首问为鸡兔同笼并要求模型先逐步推理；模型把推理解题步骤写在**最终答复正文**里，这是最终答案内容不是宿主隐藏reasoning，未被UI隐藏。随后真实请求只调用一次echo（message `QUIET_THOUGHT_OK`）后只回复done。模型实际产生了独立reasoning（仅Ctrl+O可见时计时18s/文本摘要佐证）。
2. `default-hides-thought-and-tool-detail.png`：默认rich主显示在该echo回合实际只见
   `[OK] echo QUIET_THOUGHT_OK`、`done`；**没有 `Thought for 18s · ...`灰色思考摘要，也没有 `Echo: {"message":"QUIET_THOUGHT_OK"}`工具明细**。默认更安静，用户任务/最终答复保留。
3. `ctrl-o-shows-tool-detail-and-thought.png`：按Ctrl+O后同一屏实际出现工具明细 `Echo: {"message":"QUIET_THOUGHT_OK"}`（成功短echo的保留详情），并出现 **`Thought for 18s · The user asks to call echo once with message QUIET_THOUGHT_OK, then reply only "... (ctrl+t 展开)`**、下方`↓ 4 lines below`指示展开后的思考行（受视口高度在下方）。说明审计层仍保留丰富信息、默认compact只是不绘制思考噪声。
4. `/exit`正常回PowerShell、窗口F4关闭、CLFCode进程0。证据仅本目录两PNG+README；未把弃用smoke39纳入。

## 边界
- 真机证明默认紧凑隐藏实际存在的独立思考行、Ctrl+O详细显示思考摘要并自动进入展开态（有额外4行在视口下方）；没有逐行滚动截全每个推理行，也未真机单独验证Ctrl+T在compact强制显示或verbose=true自动展开，这些由策略单测覆盖。
- 模型在最终答复中自行写出的推理步骤属于正文，不是隐藏reasoning，本轮不裁剪正文以免篡改回答。
- 不改变模型推理、快照、落库、脱敏内容；legacy非rich保持旧显示策略（策略单测）；无正式UI-M/golden/90项回填；整体目标未完成active。
