状态：已批准

# 设计-UI界面信息显示优化（长期方案：视图协议 + 后端只读观测 + TUI 呈现）

- **状态**：**已批准 v1.2（2026-12-15；用户授权补充后经两轮独立审查修订）**；长期专题，不进入当前 G0→M→C-high→S0→B→S1-S9 主序；测试方案另写，测试批准前不编码。
- **上游依据**：`.dsh/plans/analysis/分析-UI界面信息显示优化.md`（2026-12-15 已批准，含用户指定 DSHTerm 调研 §二）。
- **用户吸收决定**：采纳 DSHTerm/DSH 的分层与呈现范式；结合 CLFCode 现状把必要的后端补充一并纳入设计；**坚持前后端功能分离**，必要时设置中间协议/配置。只吸收设计与交互，不复制 DSHTerm/Claude Code 代码，不引入 Node、DSH 运行时或新第三方库。
- **v1.1 新增依据**：用户要求再参照 **Claude Code CLI** 的显示方式，重点处理**滚动显示区的内容丰富度与降噪**。本机 CLI `2.1.345` 及官方交互模式/设置说明（只作设计参考）见 §3.5；相应调整了默认工具块密度、`Ctrl+O` 全局详情视图、`ui.verbose` 调试展开与重复调用归并，替换 v1.0 中「默认全显示前4行 / Ctrl+O 只展开最近块」的较噪方案。
- **v1.2 复核修订**：按独立架构/可测试性审查冻结可断言规则，统一工具卡/outcome 口径，CUA 脱敏输入与详情上限，后端 diff 事实 owner，subagent 类型化通知 tap，Activity generation/无锁快照/active-only，敏感/宽度净化、配置键位真值表；重复调用归并移为 V1b 可选，不作为 V1 门槛。冲突处由 §十三 规范优先。
- **范围**：CLFCode 终端 TUI（FTXUI）的信息显示长期改进，以及为它服务的 core 只读展示事实/活动观测接口；不改变 Agent 工具语义、安全确认、多模态/CUA/subagent 的业务行为、模型输入或会话 JSONL 的既有含义。
- **前置**：分析、设计 v1.2、测试 v1.0 均已批准（2026-12-15）；当前源码无本设计的实现。实施会改共享 TUI/事件文件，必须排在阶段边界（见 §九）。

---

## 一、目标、原则与已收敛取舍

| 原则 | 设计落法 |
|---|---|
| **后端只产出领域事实** | core/各 Manager 提供工具结果事实（命令/退出码/耗时/路径/diff hunk/摘要）、任务生命周期与进度、todo、用量、CUA 状态等；**不拼 `✓ / ● / ⎿`、不决定颜色/缩进/列宽/折叠**。新增字段只追加、带默认值 |
| **展示适配层独立** | 新增不依赖 FTXUI/ANSI 的 `clf_view`：把领域事件/结果归一为类型化视图事件，把各 Manager 的活动快照合成只读投影；类似 DSHTerm `bridge.js`，但为进程内 C++ 静态库、非独立进程 |
| **TUI 只渲染和交互** | `clf_tui` 消费版本化 `CLFViewEvent`/`CLFViewSnapshot`，负责角色样式、紧凑/详细两种对话投影、活动条/详情、按键（`Ctrl+O` 详情、F2 活动、`/tasks`）、plain 回退；不解析工具 stdout、不扫描日志猜任务状态 |
| **事实来源唯一** | 运行任务数量/状态只来自各 Manager 的 `ICLFActivitySource` 快照；todo 仍是独立的模型计划；已完成通知来自原有通知事件。UI 不把估算当事实 |
| **可选中间协议先够用** | 首版定义**进程内纯数据、带版本号的 `CLFViewContract v1`**（C++ structs，无 FTXUI、无 ANSI、无裸 HWND）。同进程 C++/FTXUI 不需要额外 NDJSON/子进程；以后外置 UI 时只把同一合同编码 JSON 传输，不让 core 改口 |
| **渐进兼容/安全降级** | 旧 `CLFEvent`/旧文本渲染路径在过渡期保留；新投影优先用结构字段，缺字段回退摘要；`ui.render_mode` 可回旧/纯文本；工具原文是不可信数据，转义控制码、不把 stdout 当 ANSI/标题；旧会话/旧测试可回退 |

已吸收/不吸收的 DSHTerm 取舍（详见分析 §二、§八）：

- **吸收并校正**：DSHTerm 的按工具人话化摘要、紧凑 diff 卡（新建/修改、增删统计、头尾折叠）、todo 仅在有内容时显示摘要、状态栏只显示运行中的 `↳N 代理`/`▶N 任务`及回合计时、窄窗优先级截断、ASCII spinner、无色/plain 回退、重连清空过期运行计数都保留。工具调用与结果在 v1.1 合为**同一个工具卡**：运行中标题行是 `⋯ <tool> <动作摘要>`，终态原地收敛为 `✓/✗ <tool> <结果摘要>`，不再永久保留两条重复的调用/结果行；详细视图里才分开展示完整 input 与 output。
- **改造吸收（Claude Code CLI 校正）**：DSHTerm/Claude Code 都支持按需展开，但 Claude Code 默认更克制：工具调用以短摘要呈现、整个 transcript 用 `Ctrl+O` 切详细视图、`verbose` 才实时全量。本设计采用 **Claude Code 的全局详情 + 默认降噪** 作为 v1.1 主策略（不再默认每工具前4行，也不把 Ctrl+O 只用于最近块）。`Ctrl+T` 思考、`Ctrl+R` 历史折叠保持不变；`F2`/`/tasks` 为 CLFCode 自己的活动详情入口，F12 是 CUA 唯一急停键不得占用。
- **不吸收/还要超过样例**：不照搬 Node/DSH 依赖；不照搬 Claude Code 的私有实现/主题细节；不显示假百分比或估算完成度；DSHTerm 只显示运行数量、启终行、耗时与 `/jobs` label/kind/耗时，**没有逐任务阶段/当前工具/步数**——本设计把所需的 CLFCode 后端只读遥测一起定义。

---

## 二、分层架构与模块归属（前后端功能分离）

```
后端（clf_core / 各 Manager / tools）
  │ 现有 CLFEventBus 领域事件 + 追加的纯领域事实（耗时、结果元数据等）
  │ 只读 ICLFActivitySource 快照（subagent Manager、未来后台 Job Manager）
  ▼
展示适配层（新 clf_view；只依赖 clf_types，无 FTXUI、无 I/O）
  │ CLFUiProjector：领域事件 → 类型化视图事件/块；文本摘要/分类/折叠元数据
  │ CLFActivityHub + CLFViewStore：聚合只读活动快照、生成 UI 活动投影
  ▼  CLFViewContract v1（版本化纯数据；不是模型协议）
CLFTUI（FTXUI/CLFTerminal/ReplView/InputHandler）
  │ 只读 view events/snapshots → 渲染块、活动摘要条/展开面板、plain 输出
  │ 用户按键 → 仅调用既有命令/Manager 接口（展开/折叠只是本地视图状态）
```

### 2.1 新增模块

| 目标/文件 | 责任 | 明确禁止 |
|---|---|---|
| `src/CLFTypes/CLFActivity.hpp`（header-only，最低层） | `CLFActivityItem/Progress/Snapshot` POD 与 `ICLFActivitySource` 只读抽象；标准库/基础类型，不依赖 core/TUI | 不放 ANSI、布局、FTXUI 类型；不让 core 依赖 clf_view |
| `src/CLFView/CLFViewTypes.hpp` | `CLFViewEvent`/`CLFViewBlock`/`CLFViewSnapshot`/`CLFUiLimits`/版本常量；纯数据 | 不持裸 HWND/密钥；不复制图片内容（仅引用/占位元数据） |
| `src/CLFView/CLFUiProjector.hpp/.cpp`（新静态库 `clf_view`，只依赖 `clf_types` 及现有 nlohmann 头，**不依赖 core/FTXUI**） | 输入领域 `CLFAgentEvent`（加新结构字段）+ 活动快照；输出类型化 view blocks/notifications/activity view。按工具名/操作类型把参数与结果事实归一为调用/结果/文件引用/命令输出/diff/错误等；处理预览/截断/折叠 descriptor，不渲染颜色 | 不调用工具、不取消任务、不读会话文件、不写日志/JSONL、不发线程/网络；不把 stdout 解析成任务状态 |
| `src/CLFView/CLFActivityHub.hpp/.cpp` | 注册多个 `ICLFActivitySource`，取/合并 revision 快照，保存最近一次只读视图；供 projector/TUI拉取 | 不自己维护"影子任务状态机"覆盖 Manager 权威；不将快照写会话/历史 |
| `src/CLFTUI/CLFViewStore.*`、`CLFViewRenderer.*`（新） | 应用 view events 到 `CLFViewBlock` 列表；保留同一 store 两种投影（compact/detailed）与滚动位置；输出 FTXUI 元素或 plain 行；`Ctrl+O` 切详情、F2、`/tasks` | 不解析工具 stdout/任务日志；不直接读 Manager 内部可变状态；不改 core 业务 |
| 现有 `CLFTUI/*`、`CLFCommandDispatcher`、`CLFRepl`、`CLFInputHandler`、`CLFReplView` | 装配 view store/renderer、键位/配置；保留确认条/输入/历史/滚动/复制选择等既有能力并适配新块 | 不破坏 F12、确认、输入焦点、既有快捷键；历史回放不展示假活动 |
| `clf_core` / subagent Manager / 将来后台 Job Manager | 只追加领域事实；实现 `ICLFActivitySource`；子代理执行循环可选上报只读进度 | 不生成视图文案/颜色；不因观测阻塞或改变子代理/任务生命周期；不把实时进度写会话历史 |

- `clf_tui` 增加链接 `clf_view`；`clf_view` 只依赖 `clf_types`（及 header-only JSON）。`clf_core` **不依赖 clf_view**。main 装配 `CLFActivityHub`，把 Manager 作为 source 注册后交给 projector/TUI；生命周期按 main 现有栈顺序，不新增全局单例。`CLFPluginApi` ABI 不改。
- 现有 `CLFEventBus` 继续作为领域事件总线；不增第二个全局事件总线、不把 activity 高频更新塞入保序 `CLFEventType` 或 `CLFSessionWriter`。`clf_view` 是投影层，不是业务层；不反向调用业务对象。

### 2.2 `CLFViewContract v1` 类型化数据（设计级）

- **视图事件**（附 `protocolVersion=1`、单调 `revision`、可选关联 `turnId/callId/taskId`）：
  - `BlockOpened/Updated/Closed`：标识 `blockId`、`kind`、`status`（Streaming/Running/Ok/Failed/Cancelled/Interrupted/Notice）、`sourceId`、`title`、`subtitle`；更新按 id。
  - `ActivitySnapshot`：由 ActivityHub 生成的活动摘要/列表；只读，不是历史。
- **块种类 `CLFViewBlockKind`**：`User`、`Assistant`、`ToolInvocation`、`CommandOutput`、`FileExcerpt`、`DiffCard`、`SearchResult`、`ImagePlaceholder`、`SystemNotice`、`SubagentNotice`、`Error`、`Diagnostic/Usage`（可扩展）。
- **块显示元数据**：`title`（工具/命令名/路径等）、`subtitle`（cwd、行范围、耗时、退出码、增删计数、截断数）、`lines`（纯文本行 + 语义 tone：Normal/Muted/Success/Warning/Error/Added/Removed/Context；**不存 ANSI**）、`collapsible/defaultExpanded/previewLines`、`copyText`（原始载荷，不含装饰）、`trusted`/`sanitizeAsData`、可选附件引用（复用 `CLFImageRef`，不重造图片）。
- 所有 text 字段是 UTF-8 纯数据；**任何块标题/边界由宿主生成，不能从工具 stdout 合并出来**。后端原文（stdout/stderr/文件内容/网页片段）作为数据行单独标记，由 renderer 控制码过滤/转义和降级。
- 旧 `CLFAgentEvent` 的预拼 `m_displayResult/m_displayError/m_warningText` 是为旧渲染保留的兼容字段；v1 新 projector **不把它们当结构事实**，优先读原始 `m_arguments/m_summary` + 新领域元数据。旧 TUI/旧测试仍可走 legacy 路径，迁移完成后再决定是否弃用这些字段（不在首期删除）。

---

## 三、对话区显示设计（解决现状可读性）

### 3.1 角色与视觉语法

- **User**：`❯ 用户原文`（现有提交回显）；斜杠命令弱化显示，与普通任务文本区分（DSHTerm 做法）。
- **Assistant**：正文/流式保持主体最醒目；不以彩色底/边框淹没长文；Markdown 渲染保持现有能力并迁入 view 层。
- **工具卡（调用与结果同一逻辑块）**：每个 `callId` 一个块。运行中标题行 `⋯ <动作/工具名> <目标摘要>`（参数按工具类型解析，不打印原始 JSON）；完成/失败后原地收敛为 `✓/✗ <动作/工具名> <结果摘要>`，高信息量的 diff/诊断作为该块下方缩进附加行。错误正文首行必须直接可见；成功只是工具返回成功，不当成 UI 状态/任务计数。并行多工具以各自 `callId` 对齐，不靠相邻顺序猜。
- **系统通知/子任务结果**：独立 `Notice`/`SubagentNotice` 块，有标签/身份（不是用户输入，不是 Assistant 自述）；不混入对话角色。
- **不使用颜色作为唯一编码**：保留符号/文字标签/缩进；`color=never` 或无 ANSI 终端仍能分辨。表情仅增强，ASCII fallback 可用普通符号/文字（如 `[tool]`/`OK`/`FAIL`）。
- 与 DSHTerm/Claude Code 对齐后的原则：每个工具调用是**同一个逻辑块**，运行中占一行状态，完成后就地收敛为摘要，不再追加重复的「已启动 + 已完成」两行；用户/助手/工具/通知角色固定顺序；小 diff 是高信号例外，保持可见。

### 3.2 每工具摘要与结果类型（CLFCode 自己的工具名）

| 工具类别 | 动作/目标摘要（运行中标题；来自原始参数） | 终态摘要与附加内容（同一工具卡；来自结构化结果事实） |
|---|---|---|
| `read_file` | `read_file` + `路径:起-止`（没有范围就路径，未知总数不猜）；长路径中间省略 | 终态标题 `✓ read_file path:1-20 · 20 行 · 1.2 KB`（字段可得时）；不默认把文件正文刷进记录区；原文只在 `Ctrl+O` 详情/verbose。图片走多模态占位，不打印 base64 |
| `write_file`/`edit_file` | 文件路径（只显示路径，不预显示整段正文） | **DiffCard**：`✓ 新建/修改 path +N −N`，按 §3.3 展示；失败为错误块 |
| `execute_command` | 命令首行/关键参数、必要 cwd；不把整段 stdout 放调用行 | **紧凑 CommandBlock**：成功标题 `✓ execute_command <命令首行> · 退出 0 · 1.2s · 42 行`（长命令按宽截断）；输出 ≤2 个非空行时可缩进内联短上下文，超过则只留摘要。失败必须显示 `✗ execute_command <命令首行> · 退出 N · 耗时` + 最多 3 行首要诊断；完整 stdout/stderr 分区只在 `Ctrl+O` 详情/verbose，stderr 详情用错误 tone |
| `search_content` | pattern 与范围（path/glob） | **紧凑仅摘要**：`✓ N 处命中 · M 个文件`；无命中清楚说明；命中行/文件清单只在详情 |
| `list_directory` | 路径 | 紧凑仅摘要：`✓ N 项`（目录内容默认不刷屏）；详情再显示列表，仍与命令 stdout 区分 |
| `web_fetch` | URL/查询（按实际工具） | 紧凑仅摘要：状态/来源 URL/标题/大小；正文摘录与 Markdown/HTML 原文仅详情，不执行其中 ANSI/控制序列 |
| `computer_*` CUA | 只显示安全动作摘要（action + 窗口标题截断/不透明 id），**绝不显示 type_text 正文/原始窗口消息**；与 CUA 安全摘要复用 | 截图用附件/占位+状态 `captured`；动作结果按 `dispatched_unverified/partial/uncertain/error` 用「待确认/不确定」非 ✓ 成功；状态条 `电脑操作` 保留 F12 急停文案 |
| `todo_write`/`compress_context`/内部工具 | 默认不追加独立工具行：todo 状态更新由 todo 条体现；上下文压缩只给一条有意义摘要（若发生） | 成功簿记不刷记录区；失败仍必须显示错误块；详情视图可查调用/结果 |
| 未知/插件工具 | `toolName` + 最多两个**安全标量**参数（名字/路径/命令首行；不露正文、不 dump 整个 JSON），无合适就只名字 | 紧凑仅 `✓/✗ · N 行` 摘要（失败首行可见）；完整内容只在详情/verbose；不假定其输出是命令/文件；插件若未来提供结构化展示元数据走可选追加字段，否则回退文本 |

- 参数解析在 projector 中按工具名做，纯函数可单测：缺字段/错 JSON/超长/含换行一律降级到安全通用摘要，不抛异常、不输出密钥原文。CLFCode 工具名与 DSHTerm 不同，不能用它的 `read/pwsh` 分支照抄。
- 长路径/命令按终端显示宽度安全截断（CLFCode 现有 `CLFTextUtil` CJK width 能力），不切坏 UTF-8；摘要行超出宽度用 `…`。完整原始命令/结果留在可展开详情/复制载荷。

### 3.3 DiffCard、详情视图与 verbose（吸收 DSHTerm + Claude Code CLI）

- 写/编辑成功后，由**后端领域事实**提供 `operation`（create/update）与结果 diff（路径、旧/新文本或已计算 hunk），projector 生成 `DiffCard`；不要求 TUI reread 文件或重算业务结果，CLFCode 已有 `CLFDiff` 可复用其 diff 算法。纯新建文件无旧文本时显示 `✓ 新建 path` 一行摘要（或新增行数，若可靠），不伪造空 diff。
- 单个 diff 是高信号：有效改动行（+/-）≤24 行时全部显示；>24 显示前12+`… 折叠 N 行改动`+末6；单工具结果渲染 diff 最多60行，超出用一行摘要给行数/增删统计并提示 `Ctrl+O` 看完整。这些数值作为 `CLFUiLimits` 常量 v1，后续可配置/主题化。
- **默认紧凑（Claude Code 式）**：非 diff 工具结果（读文件/搜索/网页/目录/未知工具成功）仅一行结果摘要，不默认展示正文；命令成功只摘要（短输出≤2行可附），失败见诊断预览≤3行；错误首行/首要原因永不隐藏。诊断预览超出显示 `… +N 行 · Ctrl+O 查看详情`。
- **`Ctrl+O` 切换整个 transcript 的详细视图**（不是只展开最近一块；当前 TUI 未占用此键，`Ctrl+T` 思考、`Ctrl+R` 历史折叠保留）。详细视图与紧凑视图共用同一 `CLFViewStore`，展示每块完整细节：工具原始 input/完整 stdout/stderr、文件引用内容/搜索命中/网页摘录、长 diff 全文；Assistant 消息带时间戳/模型；默认折叠的重复调用/思考/长结果全部展开。可滚动/复制，退出仅用 `Ctrl+O`（或明确非冲突控件），**不劫持 Esc/F12/确认键**。详细内容仍受内存/输出上限并按「已截断」标注，不执行原文 ANSI。
- **`ui.verbose=true`（默认 false）**：参考 Claude Code Verbose output，富模式下把每个工具调用的完整输入/输出**实时内联**到普通记录区；用于调试 hook/插件/长命令/协议，不适合日常。详细视图随开随用，不改变 verbose 默认；plain 模式仍按原行式输出，不提供富视图键。
- 回退/历史：旧会话缺结构字段或 detail 时，紧凑视图显示旧摘要文字/通用行数，详细视图显示可得的旧文；resume 只生成最终视图块（历史不重播流式/工具运行中状态），不自动打开详情；本地视图展开不写回会话/模型上下文。

### 3.4 todo、用量与状态条

- **todo 条保持独立**：继续消费 `TodoUpdated` 的类型化快照，仅在待办非空时显示（有内容才占空间）；富显示可用一行摘要 `待办 2/5 · 当前：<in_progress>`，详细列表按现有 todo 面板/命令保留；视觉上与活动条分标题/符号。它不计入运行任务数量。
- **状态栏**延续现有字段（模型、工作区、缓存命中等）但按信息优先级布局：模型/权限（安全模式）/上下文占用（仅可靠来源）→用量（已有累计/缓存）→运行计数（非零才显示）→回合计时。窄终端按优先级丢描述段、保留安全模式/时钟；不显示静态 session id 占空间；spinner 使用 ASCII。`CLFCode` 现有行数据缺失的项不显示，不造值。
- 现有 `TodoUpdated`、`CLFAgentConfig` 用量/缓存字段能为 UI 提供的直接复用；新增 `usage/context` 快照只读，不改计费/统计语义。

### 3.5 Claude Code CLI 参照：滚动区的「内容丰富度 vs 降噪」（v1.1 新增）

**参照事实（2026-12-15）**：本机 `claude --version` 为 `2.1.345 (Claude Code)`；官方 Interactive mode 文档把 `Ctrl+O` 定义为 **Toggle transcript viewer**：显示详细工具使用/执行，每条 assistant 消息带时间戳和所用模型，并展开平时折叠的行（例如重复 MCP 调用压成一行 `Called slack 3 times`）。官方 All settings 的 `verbose` 说明：默认每个工具调用折叠成短摘要（如执行的命令和输出行数），按 `Ctrl+O` 把整个 transcript 切到展开视图；只有设置 `true` 才实时内联显示每次工具调用的完整输入输出，用于调试。参考链接：<https://code.claude.com/docs/en/interactive-mode>、<https://code.claude.com/docs/en/settings-reference>。只吸收信息层级原则，不复制其实现/私有界面代码。

**三级信息披露（CLFCode 采用）**

时间戳/模型是视图元数据：live 时由 projector 记录事件到达时间及当时模型快照，历史若有原始记录则沿用、未知则省略，不为显示新增模型协议字段。

| 层级 | 给谁/何时 | 内容 |
|---|---|---|
| L0 默认紧凑滚动区 | 日常交互；**只看高信号输出** | 用户原文、Assistant 正文/最终回答；小 diff 卡（改动本身是关注焦点）；命令/测试失败的退出码+首要诊断；权限/错误/中断恢复；todo 实质变化摘要；子代理/后台任务启终一行与本任务结果通知 |
| L1 `Ctrl+O` 详细 transcript 视图 | 用户主动想深入看时 | 同一视图库的展开投影：完整工具调用输入、stdout/stderr、文件引用内容、搜索命中、完整 diff、默认折叠的重复调用、thinking 等；每条 assistant 消息显示时间戳/模型；只读、可滚动复制，不改模型上下文 |
| L2 `ui.verbose=true` 实时内联 | 调试插件/hook/长命令/显示问题时 | 所有工具调用完整输入/输出按事件发生内联显示（默认 false）；不是日常默认，也不替代 L1 |

**默认紧凑（L0）的降噪硬规则**

1. **摘要优先、结果先行**：每个工具调用先是短「做了什么」；完成后同一块收敛为「结果是什么」摘要（退出码、耗时、行数、命中数、增删行数等）。不打印原始 JSON、完整 stdout、整段文件正文或重复的成功样板。
2. **高信号例外不可省**：写/编辑的小 diff（阈值见 §3.3）保留；命令/测试/工具失败必须露出失败状态、退出码/错误类型和首要原因（最多3行诊断，可继续看详情）；权限/安全提示、被拒绝、中断、任务异常结束、todo 完成/当前项变化、子代理结果通知不能被折叠成静默。
3. **单块就地更新，不追加双份**：每个 `callId` 只对应一个工具块；运行中显示 `⋯ <tool> <summary>`（或安静地在状态区显示），终态用同一块替换为 `✓/✗` 摘要，不再额外追加「开始」+「完成」两行；流式 Assistant 的临时行/最终全文是同一 blockId，只替换不重复打印。
4. **重复低信号调用归并**：同一 assistant 工具批中连续、同一工具名、均成功的调用在 L0 合为一行组摘要，例如 `✓ read_file ×4 · 86 行` / `✓ search_content ×3 · 12 处命中`。v1 可归并白名单仅 `read_file`、`search_content`、`list_directory`（插件/未知工具默认不归并；`web_fetch`、写、编辑、命令永不自动归并，避免隐藏高副作用/高延迟操作）。详情视图保留每个成员的完整行。组内任一失败，该成员必须单独露出错误行，不藏在成功组里。不同 assistant 回合、中间有用户/Assistant 正文、不同工具不合并；组在遇到不同块/正文或回合结束时就地固化为最终摘要。
5. **瞬态只进状态槽，不进历史**：spinner 帧、每秒心跳、流式未定稿重复、模型重试等待、活动 task 的数量/耗时/阶段刷新、内部进度快照只更新状态行/活动条（或合并刷新），不追加到滚动记录。重试结束只留最终结果/最终失败；成功重试的瞬时错误不刷屏。
6. **层级靠结构而不是装饰**：每轮之间留一个空行即可，小工具不画整宽边框/大横幅；颜色只作辅助。默认普通视图中每个工具块最多约 1-2 行摘要（diff 卡按其阈值、失败诊断按其例外），避免工具噪声盖过用户任务和 Assistant 答案。
7. **丰富度放在按需层**：用户想审计或排错时 `Ctrl+O` 一次性获得所有细节（工具输入、输出、耗时/时间戳/模型、重复组展开）；`verbose` 只用于临时调试。这样「内容丰富度」不等于「默认更吵」。
8. **历史与活动分层**：实时子代理/后台任务进度只在常驻活动条/面板（§五），不每 100ms 往 transcript 追加；transcript 只留启动/结果的通知块。完成后计数下降，历史可读。
9. **窄窗也先保留意义**：正常模式优先留角色符号/动词/目标/结果状态；参数与路径中部省略；详细视图再展示全文。不能因截断把失败显示成成功或把工具输出伪装成系统行。

**与 v1.0 的差异（本稿已替换上文章节）**：不再把所有结果默认预显前4行；改为非 diff 工具默认单行摘要、命令成功仅摘要、失败露诊断，全文统一由 `Ctrl+O` 详情获得；`Ctrl+O` 从「只展开最近块」升级为 Claude Code 式全局详细 transcript；新增 `ui.verbose` 调试直显；重复只读调用归并、同块就地更新、瞬态不落历史列为明确降噪规则。DSHTerm 的 `⚙`/`✓`、diff 卡、todo 条、运行计数、ASCII/plain 回退继续保留。

---

## 四、活动任务模型与后端补充设计（核心增量）

### 4.1 统一只读 Activity 合同（`CLFTypes/CLFActivity.hpp`）

```cpp
enum class CLFActivityKind : uint8_t { Subagent, BackgroundJob };
enum class CLFActivityStatus : uint8_t { Queued, Running, Finishing, Succeeded, Failed, Cancelled, Interrupted };
struct CLFActivityProgress {             // 全部可选；未知/不适用用 -1/空
    std::string m_phase;                // 稳定的粗阶段，如 "starting"/"waiting_model"/"executing_tool"/"finishing"；可为空
    std::string m_currentStep;          // 已净化短标签，如工具名；绝不放完整参数/文件内容/提示词
    int         m_iteration = -1;       // 已完成/当前模型轮次（生产端能准确给出时）
    int         m_completedSteps = -1;  // 可准确计数时
    int         m_totalSteps = -1;      // 仅在生产端有真实计划总数时；未知 -1，不估算
    long long   m_tokens = -1;          // 仅运行中能线程安全读到时；否则 -1
    long long   m_lastActivityMs = -1;  // 距最近可观测活动毫秒；未知 -1
};
struct CLFActivityItem {
    std::string m_id;                   // Manager 权威 id（subagent taskId/jobId）
    CLFActivityKind m_kind;
    std::string m_name;                 // 已净化/截断显示名（subagent description/job label）
    CLFActivityStatus m_status;
    long long m_startedAtMs = 0;        // 墙钟或 steady 起点由 provider 统一转换为 epoch ms，仅显示用
    long long m_endedAtMs = -1;         // 终态可用，否则 -1
    std::optional<CLFActivityProgress> m_progress; // 无可靠数据则 nullopt
};
struct CLFActivitySnapshot { uint64_t m_revision = 0; std::vector<CLFActivityItem> m_items; };
class ICLFActivitySource {
public:
    virtual ~ICLFActivitySource() = default;
    virtual CLFActivityKind kind() const = 0;
    virtual CLFActivitySnapshot snapshot() const = 0;   // 线程安全：锁内拷贝小快照
    virtual void setChangeNotifier(std::function<void()> cb) = 0; // 可选；只通知"有变化"，不在锁内/不在渲染线程做重活
};
```

- **权威性**：`snapshot()` 由 Manager 加锁生成，包含它认定的当前/最近任务；`m_status` 非终态的才是运行计数。已移除的旧任务不存在于快照；终态通知走既有 transcript。UI 不本地创建任务、不猜完成。
- **修订号**：provider 每次状态/进度变更新 `m_revision`；Hub 记录每个 source 的 revision，只接受新 revision 完整快照替换，旧回调/旧复制丢弃。Manager 重建/重连时 revision/generation 重新起算且 Hub 清空旧条目——对应 DSHTerm `hello.ok` 清空计数。
- **刷新方式**：低开销拉取 + 合并唤醒：Manager 在锁外调用 notifier（或设置原子 dirty 标志）；TUI 的现有刷新循环/FTXUI Custom 事件合并到下一帧，在非渲染关键路径取 `snapshot()` 小拷贝后更新投影。不把每个进度 step/流式 token 写进 `CLFEventBus`/`SessionWriter`；高频进度最多合帧显示，终态必须最终可见。渲染线程不阻塞等 Manager 锁；providers 保证快照小（只活跃/近期任务，有上限，如显示最多 50 项其余只计数）。
- **不持久化**：活动快照只是运行态 UI；不写会话、不进模型上下文、不跨 resume 重建"运行中"。历史完成结果仍由原有通知/turn 记录负责。

### 4.2 subagent 后端补充（对已批准设计 v3 的只读追加，不改行为）

已批准 v3 现状：`CLFSubagentTaskInfo{taskId,name,status,depth,tokens(完成时),startedAt}`、`listTasks()`；通知走 emitContent，明确不新增总线事件。这只能提供"运行中/完成 + 耗时"，不够回答"进行到哪"。本设计新增：

1. **Manager 实现 `ICLFActivitySource`（kind=Subagent）**：`snapshot()` 从现有 Task registry 生成 `CLFActivityItem`：id=taskId，name=已净化 description，status映射 Running→Running、终止态保留/近期可退出快照，startedAt，endedAt；仅非终态计活动数量。`/subagent` 管理命令语义不变；活动源只读。
2. **只读进度观测（可选字段，后端补充）**：
   - `CLFSubagentManager::Task` 增加独立线程安全的 progress 小结构（mutex/atomic；不通过读取子 agent 内部非线程安全容器）。
   - 子 `CLFAgentLoop` 新增**可选** `ICLFAgentProgressObserver`/等价回调，仅在明确检查点上报：开始→等待模型响应→模型返回工具调用→每个工具完成→下一模型请求→组装结束。字段只包括阶段、工具名（不含参数/正文）、已完成/总步数（若总数不可靠则不填）、可选本轮 iteration/token 原子快照。**回调必须 try/catch 隔离、非阻塞、不得改变子代理行为/取消/落库，也不得把进度写会话或通知**。
   - `CLFSessionUsage` 运行中 token 若无法无锁安全读，则 `m_tokens` 保持 -1，不为了 UI 破坏"完成时才缓存 tokens"的已批准约束；后续需单独评审是否新增原子 usage 快照。
   - 无进度信号（旧代码/尚未接入/子工具不支持）→ `m_progress=nullopt`，UI 只显示 `运行中 · 耗时`；任何阶段/步数不得靠估算、日志解析或模型声称推断。
3. **安全**：进度 `currentStep` 只允许工具名/固定粗阶段等非敏感短标签；不能放 prompt、参数、stdout、路径中的用户隐私；显示名沿用现有 name 净化（≤40 字符）。
4. 这属于对 subagent 设计 v3 的**只读观测补充**：功能/状态机/通知/门禁不改；实施时在 subagent 设计中补对应条款/测试，或作为本设计批准的配套变更记录，不能在未批准前直接改已批准行为。

### 4.3 后台任务（未来 B 批次）需要满足的 UI 后端合同

当前无后台底座/后台 shell 的活跃计划；本设计**只冻结 UI 看到的合同**，不越权设计其执行语义。B 的分析/设计/测试必须明确并实现：

- 明确"后台任务"定义；只将真正后台执行的任务注册为 `BackgroundJob` source（前台/短命/仅用于内部调度的作业不显示，参考 DSHTerm bridge 过滤前台 job 的问题）。用稳定 jobId；字段至少 `label/name`（净化截断）、`kind`、`startedAt`、状态映射 Running/Completed/Failed/Cancelled、`endedAt/detail`（如退出码/错误摘要）。
- 起止必须来自权威生命周期（登记/落终态）而非命令字符串/超时猜测；重连/resume 清空旧运行态；结束通知体现完成/失败/取消。
- 可选 `progress`：阶段/最近活动时间/可准确统计的输出了多少等；不强制每 job 有百分比。后台 shell 是否有可靠步数等由 B 设计决定；缺少时 `nullopt`。
- 数量只统计非终态；类型分别计数为"后台任务"；不要把子代理里的工具进程重复当另一后台任务（如果确有归属，B 设计需说明层次与计数规则，避免重复计数）。

### 4.4 CUA 与其他状态

- CUA v1.1 的 `电脑操作` 状态片段/F12 急停保持独立且最高优先；它属于控制开关/正在进行桌面操作的状态，不应把"功能已 ON、等待模型"算成后台任务。若 CUA 工具正在执行，原有工具调用行/等待状态可见即可；`CLFActivityKind` 首期只含 Subagent、BackgroundJob，未来确有并发 CUA 后台操作再追加。
- 权限确认条、模型提问、todo 与 activity 是不同语义区：确认/输入优先，不能被活动条遮挡；todo 是计划、Activity 是实际运行；CUA F12 始终有效。

---

## 五、TUI 布局、交互与刷新

### 5.1 固定活动摘要条（常驻但不抢空间）

- `CLFReplView` 底部结构（按现有布局演进）建议：`内容滚动区 → todo 面板（如有）→ 活动摘要条（仅活动>0）→ 展开的活动列表（仅 F2/详情）→ 临时 progress/statusLine → Tips → 命令提示 → 输入框 → 模式/状态行 → 确认栏`。确认栏仍在最靠近输入且优先显示；F12 由 InputHandler 最高优先处理。
- **摘要条**仅在至少一个非终态活动时显示，参考 DSHTerm 状态行思路但独立一行以便标题/数量清楚：
  `● 运行中  子代理 2（reviewer, tester） · 后台任务 1   [F2 详情]`
  窄窗只保证总量：`● 运行中 3  [F2]`；总宽不足时先丢示例名称；无活动时零占比较高不显示。
- 计数只在非终态：`子代理 N`、`后台任务 M`；全完成/取消/失败后下一次刷新计数下降。CUA `电脑操作` 仍由独立状态片段显示，不混入此条。

### 5.2 展开活动列表（F2 切换；`/tasks` 文本查看）

- `F2` 切换展开：在摘要条上方/下方（固定底部区域、不进入滚动历史）显示最多如 8 行活跃任务；超出提示 `… 另有 N 项（/tasks）`。列表按状态（运行中优先）再 startedAt 排序；每行：
  - 子代理：`↳ <name> · 运行中 · 12s · 等待模型 / 执行工具 read_file · 第2轮`
  - 后台任务：`▶ <label> · Running · 8s · <可选当前阶段/最近活动>`；终态短暂可显示 `✓/✗ 完成/失败 · exit 0 · 4s` 若 provider把近期终态保留在快照，否则完成通知块已在正文。
- 无可显示 progress 时只显示 `运行中 · 12s`；有 phase/currentStep 则追加；`completedSteps/totalSteps` 只有两者真实有效时才显示 `3/5 步`；绝不显示假 `37%` 或预计剩余。`tokens` 只有 >=0 才显示 `≈1.2k tok`，否则省略。
- `/tasks`（新只读命令，注册进唯一命令源）输出当前同一快照的纯文本列表/空态 `没有正在运行的任务`，在 plain/无色模式也可用；它与 `/subagent` 的管理命令职责不同（后者保留 list/on/off/kill）。首期活动面板只读，不做取消；取消继续用 `/subagent kill` 或未来后台任务命令，避免双通道不一致。
- `F2` 在输入编辑/普通按键前识别但低于 F12/ESC/确认键安全优先级；它只切本地 UI 状态，不发送字符、不清输入、不触发确认拒绝。`Esc` 仍维持中断/取消/确认拒绝语义，**不劫持 Esc 只为关闭面板**；用 F2 再关。`Ctrl+O` 只切对话详细 transcript（§3.3/§3.5），与活动面板互不混用。
- `/resume`/重连：新的 Manager 快照为空/新 generation；不显示旧进程中运行中任务。历史通知仍按历史记录弱化显示为过去事件。CUA状态仍按 CUA 设计重置，不复用旧活动。

### 5.3 完成通知与历史

- 子代理完成/失败/取消：现有通知仍进 transcript；projector 将其渲染为 `SubagentNotice`（标签「子任务结果/通知」与状态图标），明确不是用户发言；活动条在源快照中终态后减计数。通知全文仍按现有截断规则，绝不混入用户消息样式。
- 后台任务完成通知由 B 设计定义并走同类 `BackgroundJobNotice`；不必等结果模型回合。活动条不负责承担完整结果文本。
- 历史/resume 重放只显示历史通知，不重建活动条计数/不显示"运行中"。

---

## 六、中间视图协议与配置（必要且保持最小）

### 6.1 `CLFViewContract v1` 与版本边界

- 合同只定义在本仓库内部 C++类型与语义，不跨 DLL ABI、不成为模型工具协议。`kClfViewProtocolVersion=1`；字段只追加，删除/改义需升版本。`CLFViewEvent` 带单调 view revision/turnId/callId；`CLFActivitySnapshot` 带 provider revision。
- **首版不需要独立进程/NDJSON**：core 与 TUI 同进程，直接传只读数据/回调即可，避免复制 DSHTerm 的 stdio 桥成本。未来 Qt/Web/独立进程时新增 `CLFViewCodec`（JSON）与对应 transport，将同一 view contract 序列化，不让 core 改口；该 codec 不属首批实现/测试。
- 领域事实源仍由 core 类型定义（`CLFToolOutcomeMeta`、`CLFActivity*` 等），视图合同只引用纯数据，不引用 Manager 指针、FTXUI、std::function 回调进入渲染数据。

### 6.2 配置项（`ui` 顶级段，缺省安全）

```json
"ui": {
  "render_mode": "auto",   // auto | rich | plain
  "color": "auto",         // auto | always | never
  "activity_bar": true,
  "verbose": false         // 调试用：rich 模式下实时内联完整工具输入/输出
}
```

- `render_mode=auto`：交互式 TTY 用 rich；非 TTY、`--prompt` 非交互、管道或指定 plain 用纯文本。`plain` 保持/兼容旧行式显示及文本命令输出（如 `/tasks` 仍可读）；`rich` 需要 TTY。非法值回退 auto 并 warn，不阻断启动。
- `color=auto`：TTY 支持才用色；`never`/`NO_COLOR` 等价无色（仍靠文字/符号/缩进）。`activity_bar=false` 隐藏摘要素/面板，但 `/tasks` 可手动读快照；不影响后端事实采集（或按需禁用投影）。`verbose=false` 为默认紧凑记录；`verbose=true` 只对 rich 模式生效，完整输入/输出按事件实时内联，用于调试不是日常模式；plain 保持行式输出。数值阈值先固定 `CLFUiLimits`：紧凑命令短输出≤2行可内联、失败诊断预览≤3行、diff full24/head12/tail6/max60、重复只读调用≥2次成组；避免一开始暴露过多调参，后续可配置但必须 schema 验证。
- 配置文件只控制显示，不改变工具安全/模型能力/会话/权限。`CLFConfigLoader` 新增可选 `ui` 节到独立 `CLFUiConfig`（不放 core 业务逻辑）；测试应覆盖缺省/非法值回退。
- CLI `--plain`/`--no-color`（可选便利）与配置映射同一值；若首期只做配置可不加 CLI，不阻塞核心合同。建议按 DSHTerm README 的 `--plain` 方式便于非交互/脚本回归。

---

## 七、后端补充字段清单（owner、是否行为变更）

| 提供方 | 新增/补齐的领域事实（只追加/只读） | 是否改现有行为 | 主要使用 |
|---|---|---|---|
| ToolExecutor/AgentLoop 事件 | `ToolStarted` 同时带原始 `m_arguments`（现在只有 preview）；`ToolFinished` 补齐 `m_durationMs`、可选 `CLFToolOutcomeMeta`：operation/path/exitCode/耗时/结果 diff hunks（截断）、是否截断；`m_summary` 原始结果事实继续作为 detail 来源 | 仅追加字段/记录耗时，工具结果与模型可见语义不变 | Tool invocation/结果/diff 卡/预览 |
| CLFDiff/写文件结果路径 | 成功写/编辑的结果 diff + create/update 操作，复用 `CLFDiff`；失败不伪造 diff | 仅暴露事实 | DiffCard |
| 用量/上下文 | 复用现有 token/cache 数据；如有可靠的 context window/used 快照则暴露只读，否则不显示；不新增估算 | 只读 | 状态栏 |
| SubagentManager/Task | 实现 `ICLFActivitySource`；线程安全 progress（phase/currentStep/iteration/可选 steps/tokens），子 loop 可选 observer；完成态/时间；不写历史 | 只读观测；不改调度/通知/取消/落库；需要配套设计补充批准 | 活动条/详情/真实进度 |
| 后台 Job Manager（B 规划中） | 实现 `ICLFActivitySource`：id/label/kind/started/状态/结束/detail；仅真实后台任务 | 由其独立设计决定；本设计只冻结 UI 合同 | 活动条/详情/`/tasks` |
| CUA Manager | 已有 `电脑操作` 状态/reason/generation + F12；无新增强制字段 | 不变 | 状态显示，不计入活动任务数 |
| ConfigLoader | `ui` 配置独立结构/默认值/校验；非法回退 | 仅新增可选配置 | render/color/bar |
| Plugin API | 不改 ABI；插件工具无结构元数据时走通用安全摘要。将来若需可选丰富展示，另评追加版本化元数据，本设计不强制 | 不变 | 通用 fallback |

- **依赖责任**：subagent 的进度补充必须与 subagent 实现协调，不能等 UI 完成后 UI 另读子日志；后台任务的字段由 B 设计落地；CUA 的 F12/逐次确认/状态不与活动条竞争。
- **防过度设计**：首版只实现满足上述场景的最小字段；不要求每个工具都有完美 diff/进度；没有数据时 UI 优雅缺省比编造更好。

---

## 八、视觉与安全细节（设计约束）

- **颜色**：语义 tone 由 renderer 映射 ANSI/颜色别名，无色模式仍靠 role label、缩进、符号。避免纯红绿区分；对比度在深/浅主题保底（可以后加主题，首版沿用现有色彩并增加角色区分）。
- **宽度**：所有行按 `CLFTextUtil::displayWidth` 安全截断/换行，不切坏 UTF-8/CJK；窄窗优先保留角色标记、工具名/状态、错误首行、计时；扩展详情可换行不丢内容，可滚动/复制。ASCII fallback spinner/标签。
- **不可信输出**：raw stdout/stderr/文件/网页内容必须经过控制序列过滤或显示为可见转义；禁止其颜色/spinner/前缀仿冒系统块。模型 Markdown 走独立渲染规则；不得直接透传工具原始 ANSI 到 transcript 状态区。
- **隐私**：tool preview仅前几行；`type_text` 等正文不能进摘要/活动进度；任务进度只工具名/阶段，不放 prompt/参数；完整 detail 已由原始结果存会话（既有约定），新 UI 不新增持久副本。活动快照只在内存。
- **一致性**：同一 turn 的流式更新和最终消息不重复（view block by id finalize 替换流式临时）；通知不会因活动条刷新重复显示；计数与通知顺序在大体一致：工具/任务终态后计数下降，通知块随后/同时出现，不显示已终态为运行中。
- **性能**：大输出预览/折叠不一次性渲染全部每帧；活动刷新按 dirty/revision 合并，通常 ≤4Hz 或事件驱动，不打断流式；UI 线程不做磁盘/网络/长锁。
- **兼容**：`render_mode=plain`/旧事件测试保留；富模式切换不改变 core/API/模型输入/JSONL。新字段默认值让旧会话重放可用。

---

## 九、实施分期与验收边界（长期，不改主序）

| 阶段 | 内容 | 后端前置/协调 | 退出验收（正式测试后补） |
|---|---|---|---|
| **V0 合同与开关** | 新 `clf_view` 类型/projector skeleton、`ui` 配置、legacy/rich 切换；无视觉破坏 | 无新业务字段即可开始；不改 ABI | 纯类型/投影单测、配置缺省/非法、legacy 回归全绿 |
| **V1 对话可读性** | rich transcript：角色视觉语法；tool `⚙` 调用摘要块就地收敛 `✓/✗`；默认摘要优先（读/搜/网页正文不刷屏）、失败诊断必显；`Ctrl+O` 全局详细 transcript + `ui.verbose`；DiffCard 24/12/6/60；重复只读调用归并/同块更新/瞬态不落历史；通知身份化；todo 独立；plain/no-color/窄窗 fallback | V0；ToolExecutor 追加 duration/arguments/结果元数据/diff（如尚未全由 raw available 提供）；详情视图需保留可展示的原始 detail | 黄金布局/宽窄/无色/详情切换/复制；`read_file` vs `execute_command` 可辨；默认紧凑不丢失败/不泄露正文；重复组/流式去重；旧工具/输出不回归；ANSI 注入测试 |
| **V2 活动后端** | `CLFActivity.hpp` + Hub；subagent Manager 实现 source；子 loop 可选进度 observer；后台 Job Manager 接入（B 落地后）；CUA 仅保留现有状态 | 可先做接口/fake；subagent 实际接入与 S1-S4 协调；B1 落地后补 job adapter | 快照并发/revision/清理/无泄漏；运行计数准确；进度是真实数据；无数据缺省；不写会话/不影响行为 |
| **V3 活动 UI** | ActivityBar 仅活动时显示、F2 展开、`/tasks`、进度/耗时/计数、完成通知一致、resume 清空 | V1 渲染 + V2 真数据源 | 有/无/多任务、开始/完成/取消/崩溃/重连；不打断输入/确认/F12；无色/窄窗/plain `/tasks` |
| **V4 提升** | 更细进度（如果后端可靠提供）、筛选/排序/导航、主题、可访问性、按需外部 UI JSON codec | 需真实用户反馈及额外设计批准 | 可访问性/性能/兼容；不预设假百分比 |
| **外部 UI（远期）** | Qt/Web/进程外客户端消费同一 view contract JSON/transport | 独立协议设计 | 不在本设计首批测试/实现范围 |

**实施前置提醒**：2026-12-15 相关计划均已批准但仍未编码/实现（G0 完成、下一步 M1）。本设计属于长期线，先做设计/测试批准与独立 V0/V1 设计可评审；任何代码实现等 C-high 释放共享 TUI/事件文件后在阶段边界排入，不能与 CUA/subagent 并行改同一文件。subagent 进度接口是其实现的一部分，需与 S3/S4 同批修改其设计/测试，不应等 UI 最后才补。

---

## 十、未决与依赖风险

1. **B 底座未见设计**：后台 job 的权威状态/字段/是否保留近期终态由 B 决定；在本设计冻结的 UI 合同内实现，无法先显示真实 job 数据。
2. **subagent 进度需要改已批准 v3 的只读补充**：需在实施前更新批准的 subagent 设计/测试并复核；不得因 UI 需求改变其通知/唤醒/落库/并发语义或读运行中子对象造成竞态。
3. **旧测试/文案回归**：现有 qa 钉死 `✓/●/⎿` 文本；rich 模式的格式化从 core 迁移到 view 后旧 legacy 用例应保留，富模式新增 golden；切换默认显示时要明确兼容/评审，不删除旧断言掩盖。
4. **范围风险**：终端布局/卡片/折叠过度设计会降低密度或破坏现有复制/滚动；以最小可读性收益优先、用真实用户试用校准。未来跨进程 JSON 协议明确不在首期，避免无谓复杂度。

---

## 十一、批准/实施前需确认（建议值）

- **V0/V1 可先做**：DSHTerm + Claude Code CLI 风格的低风险显示改造是否优先于 subagent 主体实施？默认结论：不改变当前主序，可先评审/实现独立无共享改动的 view 库，TUI 接线等 C-high 后。
- **活动条位置/键位**：F2 切换活动详情、`/tasks` 只读、`Ctrl+O` 切换全局详细 transcript、`ui.verbose` 调试直显；是否接受（不占用 F12/ESC/`Ctrl+T`/`Ctrl+R`）。建议接受。
- **进度字段范围**：首版 UI 合同含可选 progress；实现先从 subagent 状态/耗时开始，阶段/当前工具接入随 S1-S4 后端补充；实时 tokens 未线程安全前不显示。建议接受。
- **配置默认**：`ui.render_mode=auto`、`color=auto`、`activity_bar=true`、`verbose=false`；数值阈值内置常量。建议接受。
- 本设计批准后另写 `测试-UI界面信息显示优化.md`；未批准不编码、不改测试/排期主序。

---

## 十二、修订记录

- **v1.0（2026-12-15 draft）**：首版长期方案；吸收 DSHTerm/DSH 分层，定义 `clf_view` 视图合同、工具/结果/diff 卡/todo/活动条、后端 Activity 遥测补充、配置与 V0-V4 分期。
- **v1.1（2026-12-15 draft）**：按用户要求在 §3.5 补充 Claude Code CLI（本机 2.1.345 与官方交互/设置文档）参照，重点调整滚动区内容丰富度与降噪：默认更紧凑的摘要优先、同块就地更新、瞬态不落历史；`Ctrl+O` 改为全局详细 transcript，新增 `ui.verbose` 与三级信息披露。
- **v1.2（2026-12-15 已批准）**：按用户授权完成复核；按独立架构/可测试性审查在 §十三冻结规范：工具 outcome/元数据合同、DiffCard 算法与后端 owner、块身份/幂等、瞬态重试、Activity epoch/无锁快照/active-only、类型化 subagent 通知、配置键位真值表、脱敏/宽度/详情上限；重复调用归并移出 V1（V1b 默认关闭）。§十三 与上文冲突时以 §十三 为准。

---

## 十三、v1.2 复核冻结契约（与上文不一致时以本节为准）

独立审查发现 v1.1 在 outcome、元数据、diff 行数、归并、Activity 重建、敏感字段等存在多种都“正确”的解释。以下为最终可断言口径；相应替换 §2.2/§3.2/§3.3/§3.5/§4.1/§6.2/§7/§九 的旧示例。

### 13.1 工具结果与元数据：事实与显示分开

- **outcome 不由 UI 从退出码推。** 后端每结果给 `CLFToolOutcomeMeta`：`m_outcome ∈ {Success, Failure, Cancelled, Uncertain, DispatchedUnverified, Partial}`、`m_failureKind ∈ {None, ProcessExit, ToolError, Timeout, Cancelled, PermissionDenied, Validation, SpawnFailed, Unknown}`、可选 `m_cuaStatus`（仅 CUA 原语义）、`m_processExitCode`、`m_durationMs`（实际 handler 执行，单调毫秒；不含确认/排队）、`m_operation`/`m_path`、各工具可选统计与 `m_factsComplete`。通常符号：Success→`✓`；Failure→`✗`；Cancelled→`⏹`；Uncertain→`?`；DispatchedUnverified→`↗` 文案「已派发·未验证」；Partial→`◐` 文案「部分完成」。**CUA 独立映射不合并**：`ok`→Success/`✓`；仅截图观察的 `captured`→Success 且写「已捕获（不代表动作成功）」；`dispatched_unverified`→DispatchedUnverified/`↗` 已派发·未验证（绝不 ✓/不称 uncertain）；`partial`→Partial/`◐` 部分完成（不称 uncertain）；`uncertain`→Uncertain/`?` 是否发出/结果不确定；`cancelled`→Cancelled/`⏹`；`error`→Failure/`✗`（真实错误类别）。ASCII 无色 fallback 用 `[OK]/[FAIL]/[STOP]/[?]/[sent-unverified]/[partial]` 文字，不只靠 glyph。白名单 grep/rg/findstr/diff/fc 的退出码 1 若后端判定为正常结果，必须 `outcome=Success, processExitCode=1`，显示 `✓ <tool> · 退出 1（正常结果）`，不能显示 ✗；普通非零→Failure/ProcessExit。无进程（权限拒绝、未知工具、参数/预览校验失败、spawn 失败、超时/中断）`processExitCode=null`，只显示真实错误种类，绝不造 `退出 N`；超时=Timeout，取消=Cancelled，权限=PermissionDenied。
- **事实字段（全 optional，缺失/无效即省略；projector 不从 stdout/文件正文猜）**：
  - `read_file`：实际返回起止行、`returnedLineCount`、可选 `totalLineCount`、`sizeBytes`、`truncated`；显示 ranges 用实际范围（请求越界按实际返回），总数未知不显示；1024 进制，<1024 显示 B，否则一位小数 KB。
  - `search_content`：`matchedLineCount`（匹配行去重口径由后端统一）、`matchedFileCount`、`countsComplete`；截断且不完整显示 `≥N`/「部分结果」，不得当全量命中。零命中为合法 Success 时显示 `0 处命中`。
  - `list_directory`：`entryCount`=后端实际返回的条目数（文件+目录、隐藏项口径沿用工具）、`truncated`；不完整用 `≥N 项`。
  - `web_fetch`：可选 `httpStatus`、`finalUrl`、`title`（不可信净化）、`bodyBytes`；HTTP 非2xx 的工具成败由后端 outcome 决定，UI 同时显示真实 HTTP 状态，不另判；无 HTTP 状态则省略。
  - `execute_command`：原始 stdout/stderr（分开的事实）与各自行数；**行数统计将 CRLF/CR 归一 LF、去尾部空行后的非空行数**；`m_durationMs` 同上；失败/超时/取消按 outcome。成功仅内联 ≤2 非空行 stdout（stderr 不内联除非失败诊断）；失败诊断优先非空 stderr，最多3非空行，stderr 为空取 stdout；空输出摘要「无输出」。
- **输入脱敏与 CUA 例外（优先于“详细/verbose 全部输入输出”）**：后端生成可信 `CLFToolInvocationMeta{m_safeName,m_safeTarget,m_redacted,m_detailAllowed}`；不可信/插件原始 JSON 不直接传给 projector。普通工具 detail/verbose 可显示其安全 input；**CUA `computer_*` 的 `type_text` 正文、原始按键参数、窗口消息、截图内文字一律永不进详情/verbose/复制，`m_detailAllowed=false`**；仅显示 §3.2 安全动作摘要/状态/多模态图片引用占位。`m_arguments` 仍仅作既有 writer 重建用途，不广播到 ToolStarted/新 projector；需要时由后端提供已脱敏 invocation meta。
- `CLFToolOutcomeMeta` 是只追加领域事实；`m_factsComplete=false` 或字段缺失时 projector 回退通用摘要（工具名+安全目标+成功/失败+可得的原始行数/字符数），不补造 N/耗时/退出码。历史仅保留旧文本时显示旧文，不宣称有新元数据。

### 13.2 DiffCard 算法（后端算事实，clf_view 只画）

- **依赖修正**：`CLFDiff` 属 `clf_capabilities`（FileOps），`clf_view` 只依赖 `clf_types`，不得链接/调用它；现有预览还截到约 ≤33/200 行，不能充当完整结果。由写/编辑后端 owner 在成功后生成新的纯数据 `CLFResultDiffFact{m_operation=create|update|delete|binary, m_path, m_hunks/或 old/new文本, m_addedCount,m_removedCount,m_factsComplete,m_truncateReason}` 追加到结果。**保留与渲染阈值分离**：后端结果事实保留详情到 `kDetailMaxBytes=256KiB/块`（受算法自身上限约束：若 `CLFDiff` 遇到其 200 渲染行/3000 源行/500KB 截断，必须置 `factsComplete=false` 并给原因，不能补造计数）；**60 个改动行只是紧凑视图的渲染预算，不是后端保留上限**。详情显示后端实际保留的全部文本（可超过60/可到256KiB，受算法上限），不够时标截断原因。`clf_view` 只消费该纯数据事实。
- **统计单位**：`C=addedCount+removedCount`，只数真正 `+`/`−` 改动行，不含 context/hunk header/文件名；新增计入 added、删除计入 removed、移动按 diff 算法。`factsComplete=false` 时页头显示 `+? −?` 或不显示计数，不显示精确数。
- **普通视图算法（按文件/hunk 顺序，上下文不显示）**：每个文件：C≤24→显示全部 C 个改动行；C>24→显示前12 + `… 折叠 F 行改动`（F=C−18）+ 末6。**全局预算 60 个已渲染改动行/工具卡**（不含页头/折叠提示）：按顺序消耗，到60停止后续文件；若仍有未展示改动，末尾只追加 `… 其余改动已省略 · Ctrl+O 查看详情`。边界：C=24→24；C=25→12+提示7+6=18 改动行；多文件累计到60只展示完整放入的行，不越界。
- **新建/删除/空/二进制**：create 有 N 个 added：按同阈值/预算展示 `✓ 新建 path +N −0` 及 + 行；N=0 显示 `✓ 新建 path · 空文件`。delete 对称 `−N`；二进制/不可解码只显示操作+path+可选字节数+`二进制，不展示内容`，不出伪造 +N。修改 `+N −M` 正常；仅 `factsComplete=true` 保证计数准确。
- **详情视图**：显示后端为该结果保留的全部 diff 文本（含 context 若后端保留），不受24/12/6/60普通视图阈值限制；但有界 `kDetailMaxBytes=256KiB/块、8MiB/全store`，超出丢最旧详情保留摘要；原文已丢或命中上限显示 `… 详情已截断（后端/显示上限）`，不称“完整原文”。`ui.verbose=true` 用同保留上限，也遵守 CUA 脱敏。

### 13.3 块身份、更新、幂等（测试 oracle）

- `CLFViewBlock` 键入 `(m_turnId,m_blockId)`；工具卡 `m_blockId="tool:"+m_callId`，`m_turnId` 必填；流式 Assistant `m_blockId="assistant:"+turnId`；通知 `m_noticeId=taskId+终态`。旧历史缺 ID 用 legacy 逐条独立，不合并/替换。
- Started→Running；首个终态（Ok/Failed/Cancelled/Uncertain）→closed；**同键重复同态终态幂等（不新块、不改内容/顺序）；迟到 Updated/第二次相反终态忽略并只 debug log，不复活/不翻转**。Finished 无 Started→直接建 closed 块；Started 后无 Finished→保持 Running 直到明确取消/中断/断开（resume 历史不显示 Running）。并行按 `(turnId,callId)` 配，不按到达顺序。
- 流式：`ContentDelta` 更新同一 `assistant:turnId` 临时块；最终 `AssistantMessage`/`TurnFinished` 用完整 final 文本**替换该块**，不追加第二份；重复 final 同文本幂等，冲突以已接受 final 为准并记诊断日志。Start/Finish 就地替换后块数不增。
- `CLFViewStore` 仅追加/按 ID 更新块；spinner、心跳、重绘、滚动、详情切换不改变块数/顺序；详细视图从同一 store 派生，不创建第二份消息。

### 13.4 瞬态、重试、最终失败

- 后端只对新投影提供明确分类：`CLFNoticeClass ∈ {TransientStatus, FinalError, HistoryNotice}`（追加字段/enum，由 AgentLoop/来源决定，不靠 projector 匹配“retry”文本）。流式 `ContentDelta` 是临时；重试等待/可恢复错误标 `TransientStatus`，重试耗尽/不可恢复标 `FinalError`。
- `TransientStatus` 只写独立的单行临时状态槽（可与状态行合并），**不创建 transcript 块、不改 finalized 块/会话历史、不增加 history 块数**；成功重试清除槽，普通记录只留最终成功正文/结果。耗尽时最终只追加一个 `FinalError` 块（来自最终失败事件）。若同一失败既产生 TransientStatus 又产生 FinalError，projector 按类别只落 FinalError。
- spinner 帧/计时、心跳、activity 快照刷新不进块存储；heartbeat 可重绘但不改 view content revision。确定性验收用注入假时钟/手动 pump：notifier 后下一次 pump 必须反映；真机合并帧≤250ms 为性能目标，不是精确墙钟断言。终态不得因合帧丢。

### 13.5 Activity 合同修订（替代 §4.1 的示意代码）

- `CLFActivityKind {Subagent, BackgroundJob}`；**快照只含 active（非终态）任务**，终态项由 Manager 移除；不使用 `m_endedAtMs`/近期终态保留/终态状态在 item。`CLFActivityStatus {Queued, Running, Finishing}`；subagent v3 目前只映射 Running（未产生的 Queued/Finishing 不显示），BackgroundJob 依 B 真实状态映射。终态经类型化通知到 transcript，不计活动条；`/tasks`/F2 同一 active 过滤结果，空即 `没有正在运行的任务`；摘要条仅 active 非空。完成通知与计数不要求同帧原子，只要求终态后下一次已发布快照/pump 不再显示运行中，通知最终恰一次。
- 快照替换为：`CLFActivitySnapshot { uint64_t m_epoch; uint64_t m_revision; std::vector<CLFActivityItem> m_items; }`（`CLFActivityProgress` 另见下）。Manager 在自有锁内构建新快照（≤50项 active；超出只影响显示上限不虚报总数），**锁外原子发布 `std::shared_ptr<const CLFActivitySnapshot>`**；`ICLFActivitySource::current() const` 为 `atomic_load` 无锁读取，不再让 Hub/渲染线程调用持锁 snapshot()。Hub 注册得稳定 `sourceId`；notifier 在发布后锁外调用，可跨线程、只做 dirty/线程安全唤醒，异常捕获，不重入死锁。Manager reset/重建先增加 `m_epoch`（进程内单调不复用）再发布空/新快照。
- Hub/projector 每 source 存 `(lastEpoch,lastRevision)`：同 epoch 只接受严格更大 revision；新 epoch 全量快照无条件替换该 source 旧项；旧 epoch 或同 epoch 旧 revision 的迟到回调/复制忽略，不复活旧项。各 source 独立；unregister 清项。UI 仅在泵线程提交；无锁 `current()` 的旧共享指针在 epoch 已变后不能覆盖新状态。
- 泵/线程所有权：TUI 主/渲染线程消费 `dirty.exchange(false)` + 已注册 sources 的 `current()`，只取指针/小向量到 projector；不等 Manager 锁、不在渲染线程跑工具/回调。notifier 只合并唤醒，不传状态；高频可合并，**终态移除必须在下一次泵可见**。不写会话/模型上下文；resume 新 Manager 新 epoch→旧 active 清零。
- Progress 修订：`m_phase` 闭合枚举 `{Unknown, Starting, WaitingModel, ExecutingTool, Finalizing}`（Unknown 省略）；`m_currentStep` 仅 `ExecutingTool` 的已净化工具短名，其余空；`m_iteration` 改为 **1-based 当前模型轮次**，仅 ≥1 有效；`m_completedSteps/m_totalSteps` 只有 `total>0 && 0<=completed<=total` 才显示 `completed/total 步`，否则全省略；`m_tokens` -1 未知、≥0 有效，显示 `≈` 加十进制截断一位 k（<1000 整数）；时间字段 `m_startedAtMs/m_lastActivityAtMs` 为同一单调绝对毫秒，由注入 `ICLFClock::steadyNowMs()` 提供，UI 计算 elapsed/age 并 clamp ≥0，异常/倒退省略；未知均不显示。绝不显示百分比/ETA/编造步数。真实 observer 签名在实施前随 subagent 只读补充批准冻结；Fake source 只证明 Hub/UI，不证明采集。

### 13.6 类型化 subagent 通知（后端补充）

已批准 v3 的通知是 Manager `m_output->emitContent` 预拼文本，`CLFView` 只看领域事件会漏。补充：Manager 在任务终态把已定义 `CLFSubagentCompletion{info,text,diagnostic,durationMs}` **入线程安全队列（只读类型化通知 tap），只能由 UI 泵线程取出并提交 store，绝不由子线程直接回调改视图**；不在 UI 解析通知字符串。`m_noticeId` 用 `taskId + ":" + 终态枚举码`（不用可变文案拼接），同一任务同一终态只显示一个 `SubagentNotice`（状态/耗时/截断正文）；重试/重复通知不漂移 ID。tap 不依赖 autoWake：off 用户仍在 transcript 看到结果通知，on 父模型既有 wake 路径不变。rich 模式由类型化源生成，legacy `emitContent` 同通知须抑制/不双打；`TurnStarted.m_notices` 等模型提示不算第二次用户通知。resume 只重放历史通知一次，不重新触发 tap 运行态。具体 tap 接口作为 v3 只读配套修订，不改任务状态机/通知语义。

### 13.7 配置/键位真值表与详情/净化/宽度定界

| 配置/输入 | 规则（缺省/冲突） |
|---|---|
| `render_mode` 缺省/非法 | 缺省 `auto`；非法回退 `auto`+一次 warn（不崩溃）；`auto`: stdin/stdout 均交互 TTY→rich，否则 plain；非交互 `--prompt`/管道恒 plain。显式 `rich` 非 TTY→plain+warn；`plain` legacy。 |
| `color` | `auto` 仅 TTY 且未设非空 `NO_COLOR`；`never` 或非空 `NO_COLOR`→无色；`always` 允许非TTY色但 **NO_COLOR 始终优先**；`--no-color`=never 最高。 |
| `activity_bar` | 缺省 true；false 隐藏摘要条/禁用 F2，但 `/tasks` 仍读 snapshot；不停止采集/不改通知。 |
| `verbose` | 缺省 false；仅有效 rich 生效（完整安全 detail 实时内联，上限/脱敏同 §13.1/13.2）；plain 忽略；与 Ctrl+O 同开不重复插入；unknown 字段忽略兼容。 |
| CLI | V1 纳入 `--plain`（=render_mode plain）与 `--no-color`（=color never）；配置+CLI 冲突 CLI 胜；均不改模型/工具。 |
| 键位优先级 | 1) F12 CUA急停最前（busy/确认时仍生效）；2) 确认条激活时 y/n/Enter/Esc/Ctrl+C 归确认，**F2/Ctrl+O 不消费不切换**；3) 正常输入；F2/Ctrl+O 在输入有文本时仍是控件（不插字符），Ctrl+T/Ctrl+R/Esc 原语义不变；plain F2/Ctrl+O no-op，`/tasks` 仍用。忙时允许 F2/Ctrl+O 切换只读视图，不取消回合/清输入。 |

- **详细视图数据/时钟/锚定**：live detail 来自后端已保留结构结果（≤256KiB/块、8MiB全store，超出按 §13.2 标）；resume/历史只来自会话已存文本（可能已头尾截断），缺 detail 显示可得部分并标限制。assistant 时间戳/模型：projector 用注入墙钟在流首帧（无 delta 用 final）记一次起始时间与当时模型快照；历史只有持久字段有才显示，否则两项一起省略，不冒充 history header。Ctrl+O 幂等：blocks/revision/顺序不变；再次切换恢复原紧凑锚定块 ID+块内偏移（clamp），详情滚动另记；不删除/重复块。
- **复制**：`copyText`=已归一/净化纯文本（保留换行，不含宿主图标/缩进/边框/ANSI）；不复制已丢弃内容；CUA 禁；测试精确比较去装饰文本字节。
- **净化**：不可信文本 CRLF/CR→LF；TAB 每4列展开空格；除 LF 外 C0、DEL、C1 与 ESC/CSI/OSC/BEL/BS 每字节显示 `\xHH` 文本，绝不解释为终端控制；U+202A–202E/U+2066–2069 显示 `\uXXXX`；无效 UTF-8→U+FFFD；NUL 同 `\x00`。模型 Markdown 由独立受控渲染器处理，rich 新路径不接受原文裸 ANSI。`m_name/currentStep` 仅 ASCII/已净化短标签、≤40字符。
- **宽度**：基准宽 20/40/80/120；行 displayWidth≤终端宽，不切 UTF-8 码点，CJK/超宽 emoji 按现有 width 函数、不单独丢零宽组合，无法测宽替换 U+FFFD；普通行单行截断末尾 `…`（计宽），详情长行硬换行+缩进续行不丢内容。优先级：状态/角色关键字 > 工具动词/名称与目标 basename > 失败首因/退出码 > 计数/耗时 > 可选参数；窄窗可省低优先项，但不可把失败变成功或丢状态符。`<20` 富布局不支持（可退 plain/最简一行），需不崩溃。

### 13.8 重复调用归并移至 V1b（不属 V1 门槛）

审查指出“连续/同类”与乱序完成、批完成、失败拆分、详情成员映射未冻结。为免模糊规则进入首个门槛：**V1 不做自动归并**，每调用独立卡（同块更新）；§3.5 规则4 自动归并仅作为 **V1b（默认关闭，另行设计/批准）**。前提：后端提供原始调用顺序/批完成事实与显式只读 groupable 能力（不靠工具名/read 标记猜），再冻结分组状态机/失败拆分/详情映射；不在本轮测试必过项。Claude Code 式重复折叠仍为长期方向，不虚报已落地。

### 13.9 审查结论与残余人工确认

两轮独立审查提出的阻断/高优先问题已按本节收敛；v1.2 为最终测试 oracle。以下四项为完整审查后的最终澄清：

- **安全提示/错误等价替换（B4）**：`CLFToolOutcomeMeta` 追加 `m_warnings[]`（typed code + 已净化文本/需确认原因，来自后端安全判定，非 UI 拼）、`m_errorCode`、`m_reason`（稳定类别/可显示原因）、`m_blocked`/`m_notExecuted`。`warningText` 对应安全/远端副作用提示必须在确认前由现有确认 UI 展示，完成后只保留相应 typed 状态/原因；无法提供 typed 时该条按 legacy 原文原样显示，绝不因迁移静默丢失。Fallback 未知/blocked/denied/preview invalid/File too large/File modified 等由 executor 映射到 errorCode+reason；`m_warningText/m_displayError` 仅作 legacy 输出及 typed 缺失时兼容回退。
- **verbose 与隐藏块（B8）**：`verbose` 首期启动期 bool、运行时不热切；rich 下成功簿记工具仍保留在 `CLFViewStore`（详情可见），默认 compact 只是不绘制成功 todo/compress 块，失败始终绘制；`verbose=true` 时取消成功簿记隐藏并同 Ctrl+O 一样全展开安全内容，但块数/身份不变、不重复输出。thinking 仅 Ctrl+O/verbose 展开（受现有思考内容开关脱敏约束）；`Ctrl+O` 切的是一个更详细投影，`verbose` 改默认展开级别，不产生第二套块或重复内容。
- **模式与兼容范围（B9）**：当前 v0.10.1 只有 FTXUI 交互路径；`--prompt/--prompt-file` 仍是 final-only，不因本设计输出工具流。`plain` 是 V1 **新增**的行式输出 renderer（无彩色/竖框，用于 `--plain`/非TTY兼容与测试），不再称“保留旧行式”；`legacy` 作为内部/显式兼容模式指现有 FTXUI 文本路径，`auto`: 交互TTY→rich，否则→plain，`rich` 非TTY→plain+warn。`ui.render_mode` 合法枚举为 `auto|rich|plain|legacy`（未知字符串回退 auto+warn 到 logger/启动 stderr一次）；CTest 非TTY不得只靠 auto 偶然走 fallback，rich golden 必须显式 `rich`。配置解析类型错误按现有静默忽略，未知 `ui` 字段忽略；无效枚举回退 auto 并可由 logger 记录一次。
- **view 附件与人工签认（M3 等）**：`CLFViewAttachment` 只白名单复制 `CLFImageRef` 四持久字段（path/mimeType/sizeBytes/source），**绝不复制 CUA transient captureTag/sidecar**；图片含 m_images 时占位优先、不打印 base64。`/tasks`/新键需同步帮助/提示/命令注册测试（属实施阶段变更，不推翻 legacy）。真实终端发送 F2/Ctrl+O/F12、视觉密度/隐私 verbose、真实 subagent/后台并发与卡帧必须列入人工复核，不由 fake/golden 代替。设计审查通过，可进入测试方案编制；测试/实现仍待各自批准。
