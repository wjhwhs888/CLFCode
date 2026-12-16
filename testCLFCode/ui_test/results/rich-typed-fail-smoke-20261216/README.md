# 真实 Failed subagent → 类型化失败通知（NO_COLOR / color-on），Round51 smoke29/30

- **性质**：开发者 CUA 冒烟，非正式 UI-M。
- **构建**：v0.13.1 `7b16113` 代码二进制（Round50仅文档，无新代码改动）；起始`046d285`。
- **环境**：smoke29默认rich/NO_COLOR/color off；smoke30临时配置副本仅`ui.color="always"`+脚本移除NO_COLOR，日志`render_mode=rich color=on activity_bar=on verbose=off`，加载后即删。local deepseek-flash；Windows Terminal smoke29 failtyped / smoke30 failcolor。

## 实际过程/观察
用户请求父代理调用一次 subagent `emptyreply`：不调用工具，最终回答必须是零字符空字符串。父答复waiting。子代理确实返回空回答，Manager将其判 Failed（既有规则“子任务未产生最终回答”）。

- `failed-typed-notice-nocolor.png`（smoke29，NO_COLOR）屏幕实际出现：
  ```
  [FAIL] 子任务结果 · emptyreply · 失败 · 1s
    子任务未产生最终回答
  子任务 ... 已结束，状态为 **failed** ...「子任务未产生最终回答」。
  ```
  标题由类型化视图块产生，ASCII fallback `[FAIL]`；正文灰色/无色；随后既有autoWake父模型收到类型化通知并生成解释回合（模型文本非宿主状态）。**无 legacy `⤷ 子任务 … 失败` 重复行**。
- `failed-typed-notice-color-on.png`（smoke30，color=on）：重建同一版本、默认autoWake on，同样空回答触发真实Failed：
  ```
  ✗ 子任务结果 · emptyreply · 失败 · 1s
    子任务未产生最终回答
  ```
  标题 `✗` +文字为红色 Error tone，diagnostic正文为灰/非红（显式Muted），父模型收到通知后回复一段解释。**无 legacy重复行**。
- 两次 `/exit` 正常保存退出回PowerShell、窗口关闭；temp已删；无运行中CLFCode进程。唯一子代不是模拟失败事件，而是真实Provider空答复被现有Manager判Failed。

## 边界
- 真机覆盖的是真实“空最终答复→Failed”触发路径；超时、spawn失败、取消来源等其它Failed场景未真机。父模型收到失败通知后的自然语言措辞由模型生成，不等于宿主状态成功；UI块/颜色/[FAIL]为准。
- 目视彩色截图非像素数值测量；真机仅单条Failed，未并发/重复终态/resume重放/压力。NO_COLOR下正文与背景默认灰白；color-on正文显式Muted。
- 本轮无代码改动；沿用Round49同代码树全量ctest84/84 11.66s、v0.13.1。非阶段PASS。
