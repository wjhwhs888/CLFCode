# Ctrl+O todo_write详情人话清单 smoke42（延长后连续第四批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`9482d92` HEAD + 本轮todo详情结构化生产改动；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。
- **目的**：首批将成功todo_write从默认主显示隐藏，Ctrl+O仍可见但当时是一坨handler原始JSON（审计保真但噪声大）。本轮让默认继续安静，Ctrl+O详细给人话状态清单，数据来自后端规范化的todos事实。

## 真实观察
1. 真实用户请求模型只调用一次todo_write（action create）三项：`评估旧详情` completed、`展示人话清单` in_progress、`收尾` pending；完成只回复“清单已更新。”。
2. `default-quiet-todo-panel.png`：默认rich主显示区只见用户请求与最终答复“清单已更新。”，**无`✓ todo_write`工具卡、无raw todos JSON**；底部业务待办面板仍真实显示`任务清单 1/3`、`✓ 评估旧详情`、`⏳ 展示人话清单`、`○ 收尾`。
3. `ctrl-o-readable-todo-statuses.png`：按Ctrl+O后同一主显示区实际出现
   ```
   [OK] todo_write
     已完成 · 评估旧详情
     进行中 · 展示人话清单
     待办 · 收尾
   清单已更新。
   ```
   无 `{"success":true,"todos":[...` raw JSON；状态与内容清楚可读，底部待办面板并存一致。语义tone：completed→Success、in_progress→Warning、pending→Muted（本图NO_COLOR显示普通文字，自动测试断言tone）。随后`/exit`正常回PowerShell、窗口F4关闭、进程0。

## 边界
- 真机只create含三个正常状态且内容安全；空清单、超50项截断提示、错误/恶意控制符/换行净化、未知状态、非数组/失败不造等由自动测试覆盖，不冒充实机。NO_COLOR图未目视颜色。
- 后端handler结果未改、模型可见JSON/业务待办状态/持久化未改；只从已规范化结果追加详情事实，最多保留前50项供详情，totalCount保留总数提示另有N项。`activeForm`不在handler返回的规范化todos中，本轮不显示、不猜造。
- 仅todo_write详情人话化；其他日志/原始工具详情仍按已批准审计原文；无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
