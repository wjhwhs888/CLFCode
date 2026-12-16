# UI 界面信息显示优化 — `ui.verbose=true` 与 `/help` 真机 CUA 冒烟 + F2 帮助提示

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `e1a5484`
- **依据**：设计 v1.2 §六 6.2/§13.7（ui.verbose rich）与使用者可发现性（/help 快捷键）；上批缺口“verbose 仅单测未真机”“/help 外观未测”
- **结论**：**ui.verbose=true 经临时 --config 在真实 TTY 生效：工具标题下实时内联缩进的安全 summary（当前原始 JSON）；/help 在新 rich 命令输出通道中正常显示命令列表（SGR 已剥为纯文本）。另在 /help 快捷键增 F2 行。** 非阶段验收。

## 一、代码改动（唯一源码改动）
- `CLFTUI/CLFCommands.cpp` `/help` 快捷键文案增一行：
  `  ⎿ 活动任务    F2（rich 查看/关闭正在运行的子代理与后台任务）`
  （紧接既有 Ctrl+O 行；纯帮助文字，无新逻辑/状态）。
- 未改 verbose 实现（前批已完成），本批补齐真机证据。

## 二、实际执行

- 全量构建 `cmake --build build --config Debug -j6` exit0；全量 `ctest --test-dir build -C Debug --output-on-failure -j6` **84/84 passed，15.76s**，exit0；`--version` v0.13.1。
- 临时 config：由 `agent_settings.local.json` 深拷贝到 `%TEMP%`，设 `ui.verbose=true`；`CLFCode --config temp` 启动后立即删 temp（含本地凭据副本不入库/不进日志）。日志：`render_mode=rich color=off activity_bar=on verbose=on`。
- 真实 TTY CUA（smoke13，local deepseek-flash，NO_COLOR→color off）：
  1. 请求 `请用 read_file 工具读取 VERSION 文件，并只回复文件内容。` → 真实 read_file：
     ```
     [OK] read_file VERSION:1-1 · 1 行 · 9 B
       {"content":"v0.13.1\n","success":true}
     v0.13.1
     ```
     verbose 内联已净化原始 JSON summary（缩进两格）；用户/助手仍紧凑（Final 只显示 `v0.13.1`）。证据 `verbose-read_file-inline.png`。
  2. `/help` → 显示完整动态命令段（包括 /tasks），作为有序 CommandOutput 文本，不重复、渲染正常；SGR 转普通文本；滚动提示 `↓ 42 lines below`。证据 `help-commandoutput-ordered.png`。`/exit` 正常退出。
- 证据目录 `testCLFCode/ui_test/results/rich-verbose-help-smoke-20261216/`（README+2png）。

## 三、边界/未做（不宣称）
- verbose 真机仅 read_file 成功一次；显示的是原始 summary JSON（非最终分区详情），工具失败/大输出换行/与 Ctrl+O 同开只靠自动测试。F2 帮助行源码/构建已加，但截图视口未到快捷键段，未视觉确认该行；未逐行滚动 /help 全输出。
- 未真机 `render_mode=legacy/plain`、`color=always|never`、`activity_bar=false` 下 /tasks 等组合（activity_bar=false 已另证）。
- 无 progress observer/通知 tap/完整 DiffCard/plain/详情/其他工具 facts；无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 四、下一步
Progress observer/UI-PRG、plain renderer、完整 DiffCard/详情/其他 facts；或做 legacy/plain/color 真机配置边界。
