# UI 界面信息显示优化 — ui 配置模板与 README 同步（文档/默认值，不改行为）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `89969b2`（BackgroundShell ActivitySource）
- **依据**：设计 v1.2 §六 6.2/§13.7 配置真值；`CLFUiConfig` 已实现解析（缺省 auto/auto/true/false）
- **状态**：**在受版本控制的 `config/agent_settings.json` 模板补 `ui` 节（与代码默认一致），`config/README.md` 增「三·UI」字段说明/当前实现边界/完整示例。纯文档与默认值，不改任何运行逻辑。**

## 一、改动

- `config/agent_settings.json` 在 `computer_use` 与 `logging` 之间新增：
  ```json
  "ui": { "render_mode": "auto", "color": "auto", "activity_bar": true, "verbose": false }
  ```
  与 `CLFUiConfig` 缺省完全一致；旧本地 `agent_settings.local.json` 未改、不入库、不写密钥。
- `config/README.md` 新增「三·UI — ui 参数（界面显示；先行版说明）」：
  - `render_mode auto/rich/plain/legacy`：rich 已接新视图；legacy 旧界面；**plain 新行式 renderer 尚未接线（当前仍走旧路径）**；非 TTY one-shot 不受影响；非法回退 auto warn。
  - `color auto/always/never`：rich 的 Success 绿/Warning 黄/Error/Removed 红/Muted 灰受控 SGR；主题/浅深自适应尚简。
  - `activity_bar true`：rich active 时摘要条；false 仅隐藏摘要条，F2//tasks仍可读同一快照；legacy/plain 忽略。
  - `verbose false`：rich 启动期内联安全 copyText；不改变用户/助手紧凑；与 Ctrl+O 同开不重复；当前仍原始安全 summary/预览，非最终分区美化；legacy/plain 忽略。
  - Ctrl+O/F2//tasks 简述与真实 activity 来源（Subagent/BackgroundShell），注明无 progress observer/通知 tap。
  - 完整示例 JSON 同步加 `ui` 块。
- 未修改 `CLFTypes/CLFUiConfig.hpp`、ConfigLoader、UiPolicy 或 main 行为（只是模板显式化既有默认）。

## 二、验证

- PowerShell `ConvertFrom-Json` 通过：ui.render_mode=auto color=auto activity_bar=True verbose=False。
- 全量 `ctest --test-dir build -C Debug --output-on-failure -j6`：**84/84 passed，11.91s**，exit 0（含 qa_CLFConfigLoader / UI policy 既有测试）；未改源码无需重编；`--version` v0.13.1。
- 未单独做 UI 配置组合实机测试（`activity_bar=false`/`render_mode=legacy`/`color=always|never`/verbose=true 真机等仍未逐一实测）；上文只描述当前已实现事实。

## 三、边界

纯文档/模板同步不宣称功能新增或阶段验收；plain/完整 DiffCard/详情/Progress observer/通知 tap 等缺口仍见各实现报告；90 项正式测试未整体回填；无 UI-M 签认。
