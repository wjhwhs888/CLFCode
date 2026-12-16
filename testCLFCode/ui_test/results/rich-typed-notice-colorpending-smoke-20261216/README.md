# 类型化通知 color-on 观察 + autoWake off 下次输入交付（smoke26，修复前正文绿色继承）

- **性质**：开发者 CUA 冒烟/缺陷观察，非正式 UI-M。
- **构建**：v0.13.1 `7712d23` + Round49未修tone前；默认autoWake先在会话`/subagent off`。临时 `%TEMP%` 配置副本仅 `ui.color="always"`，临时脚本移除NO_COLOR启动`CLFCode --config temp`；日志 `render_mode=rich color=on activity_bar=on verbose=off`；加载后temp config/script已删。
- **真实**：`colorcheck` subagent真实 Sleep2→`ALPHA_PENDING_731`。

## 观察
- `typed-notice-color-on.png`：`✓ 子任务结果 · colorcheck · 完成 · 3s · 8116 tok` 标题绿色；**但正文“colorcheck 回报：”/编号/命令输出整块也呈绿色**（Normal正文未显式包色，疑似延续前一行Success绿；不视为期望）。autoWake off父仅先回waiting，无新父答复。
- `pending-delivered-next-input.png`：随后用户真实发送 `刚才 colorcheck 子代理的结果是什么？只回复其中的英文大写标记。` → 父模型回复 **`ALPHA_PENDING_731`**。说明 autoWake off 的类型化结果块之外，既有 pending notice 仍在下次用户输入注入模型上下文；不是只做了显示。该截图为修复前正文颜色，内容/交付观察不受影响。
- `/exit` 正常退出；临时文件已删。

## 后续修复
Round49 将 typed notice 正文行显式设为 `Muted`，新真机 `rich-typed-notice-tone-fix-smoke-20261216` 验证标题绿/正文灰不再继承。详见 `.dsh/plans/test/报告-UI界面信息显示优化-类型化通知真机边界与颜色修复.md`。本目录保留修复前截图作为问题证据，未改写。
