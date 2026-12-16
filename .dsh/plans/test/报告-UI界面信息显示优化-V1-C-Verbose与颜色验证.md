# UI 界面信息显示优化 — V1-C ui.verbose 接线与颜色路径验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `07f6e6a`（V1-C Ctrl+O 第一版）
- **依据**：设计 v1.2 §3.3/§3.5/§六 6.2/§13.7（`ui.verbose` 仅 rich 生效、完整安全 detail 实时内联、与 Ctrl+O 同开不重复；`color=auto` TTY 且无 NO_COLOR 启用、主题 tone 映射）；测试 v1.0 UI-CFG-06/07、UI-DET-07/10 部分
- **状态**：**`ui.verbose` 渲染选项已接线并自动测试；颜色路径发现“解析支持 32/33 但 FTXUI 渲染缺映射”的实际缺陷并修复，NO_COLOR 清除的真实 TTY 冒烟见绿色成功行。** 其他详情/上限/锚定仍缺；非正式 UI-M/golden/阶段验收。

## 一、实现

### 1. `ui.verbose`（启动期 bool，仅 rich）
- `CLFViewRenderOptions` 追加 `bool m_verbose=false`（尾部，旧聚合初始化默认 false）。
- `CLFViewRenderer`：非 User/Assistant 块在 `m_detailed || m_verbose` 时都内联 `m_copyText`（Muted、缩进两格）；verbose 下这些 copyText 行用硬换行完整显示（不截断丢尾），但 User/Assistant 仍走紧凑投影（不会因 verbose 把助手全文换行）；`detailed+verbose` 同一块只展开一次（不重复）。
- `CLFViewTerminalAdapter` 构造新增 `bool verbose=false` 成员 `m_verbose`；`rerenderLocked` 将 `options.m_verbose=m_verbose`。
- `CLFRepl` 尾参新增 `bool verboseUi=false` 传入 adapter；`main` 传 `config.m_ui.m_verbose`（实际仅当 effective=Rich 创建 adapter 时生效；不是运行时热切换）。
- 说明：verbose 内联内容仍是当前可得的已净化 `m_copyText`（工具 summary 原始 JSON 等），不是最终分区详情；CUA 脱敏由现有 copyText 来源约束（尚缺 `m_safeInput` 详情）。

### 2. 颜色路径实测发现并修复 `buildStyledLine` 映射缺口
- 清除子进程 `NO_COLOR` 后日志确认 `render_mode=rich color=on`；但首轮截图成功行无绿色。排查：`CLFAnsiParser` 已解析 30–37/90–97，`CLFViewTerminalAdapter::colorize` 也发出 `\033[32m`（Success/Added）、`\033[33m`（Warning）；**`CLFReplView.cpp buildStyledLine` 的 switch 仅映射 31/36/90/96，32/33 落 default 被忽略**。
- 修复：`buildStyledLine` 新增 `case 32 → ftxui::Color::Green`、`case 33 → ftxui::Color::Yellow`（保留既有 31 Red/36 Cyan/90 GrayDark/96 CyanLight）。未改 legacy 颜色/其它 SGR 映射。
- 复测：同一 NO_COLOR 移除窗口，`✓ read_file VERSION:1-1 · 1 行 · 9 B` 显示为绿色；User/Assistant Normal 保持默认色，错误/警告/静音主题映射已有（Red/Yellow/GrayDark），本次仅冒烟了 Success 绿色实际像素。

## 二、自动验证

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0（一次因冒烟 CLFCode.exe 仍占用 LNK1168，退出窗口后重编成功） |
| 渲染器（扩写） | `.\bin\Debug\qa_CLFViewRenderer.exe` | **PASS — 6 tests / 96 asserts**，exit 0（原 5/82） |
| 接线测试（扩写） | `.\bin\Debug\qa_CLFViewTerminalAdapter.exe` | **PASS — 6 tests / 58 asserts**，exit 0（原 5/56） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **79/79 passed，11.76s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增自动断言：
- `qa_CLFViewRenderer`：助手长文+工具 copyText 长文宽度40：compact 助手尾/RAWCOPY 不可见；`verbose=true` 时 RAWCOPY 与 `VVTAIL` 可见（硬换行不丢尾）、全部行宽≤40、助手 `ASSTAIL` 仍不可见（用户/助手保持紧凑）；`verbose+detailed` 时 RAWCOPY 只出现一次，助手 `ASSTAIL` 可见。
- `qa_CLFViewTerminalAdapter`：adapter 以 `verbose=true` 构造，ToolStarted+typed Success ToolFinished summary `RAWCOPY-VERBOSE-DATA` → 视图行出现 Muted 缩进 `  RAWCOPY-VERBOSE-DATA`；再 `setDetailed(true)` 时该文本只出现一次（detailed+verbose 不重复）。

## 三、真实 TTY 第四次 CUA 冒烟（颜色路径，开发者，非正式 UI-M）

- 通过 `%TEMP%\clf_ui_color_smoke.ps1`（仓库外）在新 Windows Terminal 标签 `CLFCodeColorSmoke` 中 `Remove-Item Env:NO_COLOR` 后启动 `.\bin\Debug\CLFCode.exe`；local `deepseek-flash`。
- 日志：`UI display policy resolved: render_mode=rich color=on activity_bar=on verbose=off`。
- 修复前：`✓ read_file…` 实际无绿色（像素检查无绿色像素）→ 修复 buildStyledLine → 复测：截图 `testCLFCode/ui_test/results/rich-smoke-20261216/color-on-read_file.png` 中 `✓ read_file VERSION:1-1 · 1 行 · 9 B` 呈绿色；`> …` 用户行默认色，`v0.13.1` 正常；`/exit` 正常回 PowerShell，关闭窗口。
- **未做真实 TTY verbose=true 冒烟**：verbose 只有自动单元测试；没有修改本地配置去启动 verbose 窗口。颜色只实测了 Success 绿色；Warning 黄/Error 红/ Muted 灰映射由代码与既有 parser 映射支持，未在真实终端逐色截图验证。

## 四、未做 / 偏差（不宣称）

- verbose 仅内联当前 `m_copyText`（工具 summary 原始 JSON），非设计最终分区 detail；`m_safeInput`、stdout/stderr 美化分区、Diff 详情、完整 input/output 展示未做。
- 详情/verbose 共享保留上限 256KiB/块、8MiB/store、淘汰最旧/truncated 标记仍未实现；`copyText` 复制去装饰未接 UI 剪贴板。
- `ui.verbose` 为启动期 bool，无运行时热切换（符合设计首期）；plain 模式仍忽略 verbose/未接新 renderer。
- 颜色：未实现主题/浅深对比适配；未实测 always/never/--no-color 的 UI 组合；legacy/plain 颜色行为未变。
- 滚动锚定、流式中 Ctrl+O 实测、其它工具 stats（search/list/web）、write diff facts、typed warnings、DiffCard、Activity、通知类型化渲染仍未做。
- 无正式 UI-M/golden 签认；90 项正式测试未整体回填 PASS。

## 五、下一步

完善详情内容与上限/锚定/复制；plain renderer 与非 TTY；DiffCard 24-12-6-60 与 Activity；其余工具 facts；正式自动化与人工签认。
