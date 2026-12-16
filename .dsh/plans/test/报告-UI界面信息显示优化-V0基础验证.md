# UI 界面信息显示优化 — V0 基础验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1，起始提交 `19da5a0`（本次改动在其上）
- **依据**：`.dsh/plans/design/设计-UI界面信息显示优化.md` 已批准 v1.2（§十三冻结契约为准）；`.dsh/plans/test/测试-UI界面信息显示优化.md` 已批准 v1.0
- **状态**：**V0 基础已实现并通过新增自动化；不是 V0/V1 阶段验收，也不改变现有界面输出。** 90 项正式 oracle 未整体执行；本报告只记录本批实际执行的新增测试，不把未接入的渲染/人工项写成 PASS。

## 一、本批实现（V0 基础）

- **`src/CLFTypes/CLFUiConfig.hpp`（新）**：`CLFUiRenderMode {Auto, Rich, Plain, Legacy}`、`CLFUiColorMode {Auto, Always, Never}`、`CLFUiConfig { m_renderMode=Auto, m_color=Auto, m_activityBar=true, m_verbose=false }`，附解析诊断标志；`CLFAgentConfig` 末尾追加 `CLFUiConfig m_ui`。纯数据类型，不依赖 FTXUI，不影响模型/会话。
- **`src/CLFCore/CLFConfigLoader.cpp`**：解析可选顶级 `ui` 节（`render_mode`/`color`/`activity_bar`/`verbose`）。缺节/缺字段保默认；非法字符串枚举回退 `Auto` 并置诊断标志（每次 `resolveUi` 对应 warning 恰一条）；类型不符与未知字段静默忽略；重新加载合法值清诊断。
- **`src/CLFView/CLFViewTypes.hpp`（新）**：`kClfViewProtocolVersion=1`；块种类/块状态/语义 tone/视图事件种类；`CLFViewAttachment`（只含 path/mimeType/sizeBytes/source，四持久字段）、`CLFViewLine`、`CLFViewBlock`、`CLFViewEvent`；`CLFUiLimits` 冻结常量（命令行内联 2、失败预览 3、diff 24/12/6/60、detail 256KiB/块与 8MiB/store、活动 8 行/50 项、短标签 40）。纯数据，无 FTXUI/ANSI/core 依赖。
- **`src/CLFView/CLFUiPolicy.hpp/.cpp`（新）**：纯函数 `resolveUi(CLFUiResolveInput)` 实现 §13.7 真值表（不含任何 I/O/日志）：
  - 非交互（`--prompt`/`--prompt-file`）恒 `plain`；`--plain` 覆盖配置；`auto` 仅 stdin+stdout 均交互 TTY→`rich`，否则 `plain`；显式 `rich` 无交互 TTY→`plain`+一次 warning；`plain`/`legacy` 按指定；非法枚举回退 `auto`+一次 warning。
  - 颜色：`--no-color`/`never`/非空 `NO_COLOR` 抑制（`always` 也受 `NO_COLOR` 抑制；空串不抑制）；`auto` 仅 stdout TTY；`always` 允许非 TTY；非交互恒无色。
  - `hasNonEmptyNoColorEnv`、`uiRenderModeName`、`uiColorModeName` 辅助。
- **`src/CLFView/CLFUiProjector.hpp`（新，骨架）**：只提供协议版本与单调 view `revision`（`nextRevision`/`reset`）；领域事件→`CLFViewEvent` 的投影规则留待 V1。
- **`src/CLFTypes/CLFPlatform.*`**：新增纯取数 TTY 原语 `stdinIsTty()`/`stdoutIsTty()`（Windows `_isatty(_fileno(...))`；POSIX `isatty`，未验证分支照旧标注）。
- **`src/CLFCore/CLFArgParser.*`、`src/main.cpp`**：解析器识别 `--plain`、`--no-color`（V1 实际生效前暂不写入 `--help`，避免宣称尚不存在的效果）；main 在 logger 初始化后计算有效策略、logger 输出每条 warning 一次，并 info 记录 `UI display policy resolved: render_mode=... color=... activity_bar=... verbose=...`。
- **`src/CMakeLists.txt`**：新增静态库 `clf_view`（当前仅 `CLFUiPolicy.cpp` + 头），只 `PUBLIC clf_types`；`clf_tui` 增链 `clf_view`；`clf_core` 不依赖 `clf_view`。测试注册 `qa_CLFViewContract`、`qa_CLFUiPolicy`（链接 `clf_view`，后者另链 `clf_core` 测配置/CLI）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0；`clf_view.vcxproj`、`CLFCode.vcxproj`、两个新 qa 均生成 |
| 新合同/骨架测试 | `.\bin\Debug\qa_CLFViewContract.exe` | **PASS — 6 tests / 49 asserts**，exit 0 |
| 新配置/策略测试 | `.\bin\Debug\qa_CLFUiPolicy.exe` | **PASS — 11 tests / 230 asserts**，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **74/74 passed，11.68s**，exit 0（原 72 项 + 新 2 项） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFViewContract` 断言：协议版本/事件默认值/块默认值/附件四字段/tone 默认/枚举关系/`CLFUiLimits` 全部冻结数值/projector revision 与 reset 实例独立。
`qa_CLFUiPolicy` 覆盖：缺省与空配置（含其他配置项不受影响）、全字段合法值、所有合法枚举值、非法字符串回退与警告计数、重新加载清诊断、类型错误/非对象/未知字段忽略、`auto` 四种 TTY 组合、显式 `rich` 非 TTY 回退+一次 warning、`plain`/`legacy`、`color` 全矩阵与 `NO_COLOR` 空/非空、`verbose`/`activity_bar` 解析、CLI `--plain`/`--no-color` 解析与覆盖优先级、非交互纯决策无色、名称辅助。

## 三、与测试方案的关系（未整体回填 PASS）

- 本批自动化覆盖 UI-CFG-01..09 中的**配置解析与纯策略决策部分**；未把整条 UI-CFG 记为 PASS。理由：其中多项 oracle 还包含真实启动/renderer 输出、logger 落盘恰一次、旧行式/富样式等端到端观察，本批尚无 rich/plain renderer。
- UI-CFG-02 的 warning 列表由纯函数返回并已有单测；main 在 logger 初始化后逐条 warn 的落盘次数/真实 CLI 启动路径**未做自动化实抓**，留 V1 接线后按原 oracle 补。
- UI-CFG-10（只读对照完整模型请求/JSONL）**NOT RUN**；本批只 spot-check 其他 `chat_completions.max_tokens` 不因 `ui` 节变化。
- 其余 VIEW/ID/TR/DIF/DET/REN/ACT/PRG/SUB/JOB/E2E/M 项仍 **NOT RUN 或 BLOCKED**；测试方案 §七的 90 项计数不变，无正式 PASS 回填。

## 四、明确未做 / 偏差（不宣称）

- **没有 rich/plain 渲染器、没有 `CLFViewStore`、没有活动条/详情/`Ctrl+O`/`F2`/`/tasks`**；interactive 默认仍走现有 FTXUI 路径，用户不会看到默认界面变化。
- `--plain` / `--no-color` 目前只被解析并折算进有效策略与启动 info 日志；**不改变当前交互渲染输出**（`--plain` 并不让现有 TUI 变成 plain renderer）。V1 实际生效前不写入 `--help`/README；本批先把 CLI→策略通道落好并如实标注。
- `CLFUiProjector` 仅版本/revision 骨架，没有 `CLFAgentEvent`→`CLFViewEvent` 映射；ToolExecutor/事件的后端事实字段（`CLFToolOutcomeMeta`、invocation meta、diff fact、typed notice/activity 等）**均未改**。
- `config/agent_settings.json`、`config/README.md`、本地 config 未改（避免在显示未生效前让用户以为 `ui` 已控制界面）；`ui` 缺省走代码默认值，行为与旧版一致。
- 未做真实终端人工视觉/按键复核（M 项），不存在 UI-M PASS。

## 五、下一步（按已批准设计继续）

1. **V1 后端事实**：ToolExecutor/AgentLoop 追加 outcome/invocation/duration/diff facts（只追加字段；CUA 脱敏/永不入详情）；写文件结果 diff 事实（后端 owner）。
2. **V1 投影/Store/Renderer**：`CLFUiProjector` 实现块身份/就地收敛/流式替换/瞬态不入库/Diff 24-12-6-60/净化与宽度；`CLFViewStore` + rich/plain renderer + `Ctrl+O`/`ui.verbose`/`--plain`/`--no-color` 实际接线；随后按测试方案逐项补自动 oracle 与报告，再排真实 TTY/CUA 人工复核。
3. **V2/V3**：Activity 合同/Hub、subagent source/observer/typed tap、后台 job source、活动条/F2/`/tasks`（真实后端相关依赖按届时的批准状态处理）。
