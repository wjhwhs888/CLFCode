# CLFCode 系统架构设计

> 更新日期：2026-12-11 | 对应提交：`e317a04`（v0.10.1）

## 1. 概述

CLFCode 是一个本地运行的 AI Coding Agent。用户通过终端 REPL 交互，Agent 通过 HTTP 调用 DeepSeek API（OpenAI 兼容协议），利用工具层（文件操作、命令执行、搜索、网络）完成开发任务。

自 v0.10.0 起，**生成与显示解耦**：AgentLoop 只生产事件，`CLFEventBus` 统一分发，TUI 与 `CLFSessionWriter` 作为订阅者各自消费（会话记录"产生即存盘"）。`CLFTypes/CLFEvents.hpp` 即协议合同——接入 Qt / 网页等新界面只需订阅事件，不改 core（跨进程编解码为后续批次）。

工具面共 **11 个**：4 个能力域插件（文件操作 / 命令 / 搜索 / 网络，合计 7 个工具，DLL 可热插拔，经 `/plugin` 管理）+ 4 个 core 内建工具（任务清单 / 上下文压缩 / 时间 / 回显）。

## 2. 架构图

```
┌──────────────────────────────────────────────────────────────┐
│  main.cpp — 组合根                                            │
│  CLI 解析 · 配置加载 · 日志 · 插件装配 · REPL 启动              │
└──────┬───────────────────┬───────────────────┬───────────────┘
       │                   │                   │
┌──────▼────────┐  ┌───────▼──────────┐  ┌─────▼───────────────┐
│ clf_tui       │  │ clf_tools        │  │ clf_network         │
│ FTXUI 组件树  │  │ 内建工具注册      │  │ HTTP / SSE 传输     │
│ Repl/ReplView │  │ 命令·搜索·抓取    │  │ CLFHttpClient       │
│ InputHandler  │  │ 插件工具装配      │  │ CLFThinkingIndicator│
│ Terminal      │  └───────┬──────────┘  └─────────────────────┘
│ EventAdapter  │          │
└──────┬────────┘          │
       │        ┌──────────▼───────────────────────────────┐
       └───────►│ clf_core                                 │
                │ AgentLoop（编排）· ToolExecutor           │
                │ ToolScheduler（并发调度）· Context/Window │
                │ ProtocolAdapter · MessageCodec            │
                │ SessionWriter/Replayer · PluginManager    │
                │ SecurityPolicy · SystemPromptBuilder      │
                └──────────┬───────────────────────────────┘
                           │
        ┌──────────────────┼───────────────────┐
        │                  │                   │
┌───────▼──────────┐ ┌─────▼────────────┐ ┌────▼──────────────┐
│ clf_capabilities │ │ clf_plugin_api   │ │ plugins/*.dll     │
│ FileOps / Diff   │ │ 跨 DLL ABI 唯一头 │ │ tools.fileops     │
└───────┬──────────┘ └──────────────────┘ │ tools.command     │
        │                                 │ tools.search      │
        │                                 │ tools.web         │
┌───────▼─────────────────────────────────┴───────────────────┐
│ clf_types                                                    │
│ 事件协议/总线 · 平台层 · 进程运行器 · 编码 · 文本工具 · 定时器  │
└──────────────────────────────────────────────────────────────┘
```

**依赖方向**：`clf_tools → clf_core → clf_capabilities → clf_types`；`clf_tui → clf_core`（+ FTXUI）；`clf_network → clf_types`；`clf_plugin_api` 为纯接口目标（插件与宿主共享，禁依赖其目录之外）；`main` 组装（无环依赖 ADP）。

## 3. 模块职责

### main — 入口编排（169 行，只做装配）

- `findProjectRoot`（从 exe 向上找 `CMakeLists.txt`）+ 配置加载（`.local.json` → 环境变量 → `agent_settings.json`）
- 日志初始化、`set_terminate` 全局兜底、控制台编码初始化
- 插件管理器 `loadAll()` → `CLFFileServiceProxy` 注入 → `CLFAgentLoop` 构造 → `registerBuiltinTools` + `registerPluginTools`
- 非交互模式（`--prompt` / `--prompt-file`）或交互模式（`CLFTerminal` + `CLFRepl`）

### clf_types — 基础类型（无项目内依赖）

| 类 / 文件 | 职责 |
|-----------|------|
| `CLFEvents.hpp` | 事件协议 v1 合同：23 事件四类（Live 语义帧 / 增量旁路 / 双向请求-响应 / History 重放）+ 渲染切轨追加（`TurnError` / `DiffPreview`）；枚举值即合同，只能追加 |
| `CLFEventBus` | 每订阅者独立线程 + 异常隔离；`Lossless`（语义帧，满则阻塞生产者）/ `Coalescing`（增量帧，满则丢旧留新）双通道；4096 事件历史环；`publishRequestAndWait` 请求-响应等待表 |
| `CLFPlatform` | 平台原语收敛：控制台编码/尺寸/输入模式/光标、剪贴板、可执行目录、临时路径、错误弹窗抑制 |
| `CLFProcessRunner` | 子进程执行 + 取消检查点 + Job Object 杀进程树 |
| `CLFEncoding` | UTF-8 校验、宽窄字符路径转换 |
| `CLFTextUtil` | 行/字节切分工具、输出限流（头尾各半截断）、时间戳格式化 |
| `CLFPeriodicTimer` | 条件变量定时器（`stop()` 不等剩余间隔，回调异常内兜） |
| `CLFTypes.hpp` / `ICLFOutput.hpp` | 基础 POD（`CLFMessage` / `CLFToolCall` / `CLFToolResult` / `CLFTodoItem`）与输出四窄接口 |
| `CLFSessionUsage` | 会话用量累计 POD |

### clf_core — Agent 核心

**编排**

| 类 | 职责 |
|----|------|
| `CLFAgentLoop` | 回合编排骨架（`prepareTurn` / `requestAssistantTurn` / `executeToolCalls` / `runWrapUp`）；流式与同步双模式；事件发布唯一生产者 |
| `CLFToolExecutor` | 单工具执行：安全策略检查 → 确认 → handler 调用 → 结果格式化/截断 → `ToolStarted`/`ToolFinished` 成对发射 |
| `CLFToolScheduler` | 多工具并发调度：`m_isConcurrencySafe` fail-closed 分类（读类并行、写类与命令串行）、首个失败短路、进度上报 |
| `CLFSystemPromptBuilder` | System Prompt：模板 → 动态上下文（Git/OS/Shell）→ 项目规则 → L1 宪法 + Skills → Token 预算，合成单条 system 消息 |

**上下文与协议**

| 类 | 职责 |
|----|------|
| `CLFContext` | 对话历史、token 估算（ASCII 0.25/字、CJK 1.5/字）、system 永不截断、长消息保护 |
| `CLFContextWindow` | 上下文窗口压缩与摘要触发 |
| `CLFProtocolAdapter` | OpenAI 兼容协议序列化/反序列化（请求构建 + 响应解析） |
| `CLFMessageCodec` | 会话 jsonl 编解码（header / turn / event_log / todo_snapshot 四类行） |
| `CLFStreamAccumulator` | SSE delta 累积（文本 + tool_calls 分片合并） |
| `CLFRetryPolicy` | HTTP 状态码分类重试（致命 1 次 / 其他 4xx 2 次 / 429·5xx·网络 3 次） |

**会话持久化**

| 类 | 职责 |
|----|------|
| `CLFSessionManager` | 会话文件生命周期（创建/归档/清理/旧文件迁移） |
| `CLFSessionWriter` | 事件订阅者：`TurnFinished` 组装 turn 行、工具明细写 event_log、`TodoUpdated` 即时快照（"产生即存盘"） |
| `CLFSessionReplayer` | resume 回显：event_log 权威重建 → 发 History* 事件组（老文件 turn 内 tool 兜底） |
| `CLFSessionFileCtx` | 当前活动会话文件上下文（轮转/门面） |
| `CLFSessionSummarizer` / `CLFSummaryCache` | 会话摘要生成与缓存 |

**安全 / 配置 / 插件**

| 类 | 职责 |
|----|------|
| `CLFSecurityPolicy` | 四模式安全策略（auto/analyze/edit/manual）+ allowlist + 危险命令检测（`CLFDangerousCommandDetector`） |
| `CLFConfigLoader` | 配置解析 + 环境变量覆盖 + 项目根目录管理 + 版本文件三态读取 |
| `CLFPluginManager` | 扫描 plugins/ → 版本闸门 → 服务依赖图（拓扑/环检测）→ 加载/卸载/热替换 → 服务注册表路由；单插件失败隔离 |
| `CLFHostApiImpl` | 宿主 API 实现（注入插件的宿主面：日志/配置段/服务查询/跨边界内存通道） |
| `CLFFileServiceProxy` | 文件服务转发代理（插件实现 → core 消费） |
| `CLFSkillLoader` / `CLFProjectRulesLoader` | `data/skills/` 规则加载（L1 常驻、L2/L3 按需）+ 项目规则文件 |
| `CLFArgParser` | CLI 参数解析（`--prompt` / `--config` / `--allow-write` …） |
| `CLFSubprocessRunner` | argv 化子进程门面（git 等固定命令免转义） |
| `CLFTodoStore` | 待办清单状态（并入会话快照，不独立落盘） |
| `CLFPasserby` | 旁路提示（主动插入的轻量上下文） |
| `CLFSystemInfoProvider` | OS / Shell / 架构等动态上下文采集 |

### clf_tools — 工具层

- `CLFBuiltinTools`：core 内建工具注册（`todo_write` / `compress_context` / `get_current_time` / `echo`）+ 统一 `registerBuiltinTools` 入口
- `CLFCommandToolHandler` / `CLFCommandExec`：shell 命令执行（argv 双模、超时 120s/600s 可配、头尾截断、错误归一化）
- `CLFSearchToolHandler` / `CLFSearchContent`：文本搜索（扩展名白名单 + 忽略目录 + 非法 UTF-8 行跳过）
- `CLFWebToolHandler` / `CLFWebFetch`：URL 抓取（1MB 上限 + head/tail 截断 + 不携带凭据）
- `CLFPluginTools`：插件工具装配（`registerPluginTools`，插件元数据 → `CLFTool` 路由表）

> 文件类工具（`read_file` / `write_file` / `edit_file` / `list_directory`）已随 FileOps 域迁入插件 DLL，handler 实现在 `clf_capabilities`。

### clf_capabilities — 能力层

- `CLFFileOps`：文件读写、目录列举、边界校验（`weakly_canonical` + 逐段比较）
- `CLFDiff`：行级 diff（写文件预览数据源）
- `CLFFileServiceImpl` / `CLFFileOpsHandlers`：文件服务实现与 handler 适配（插件经 `clf_plugin_api` 调用）
- `CLFHandlerScaffold`：handler 脚手架（参数解析/错误归一）

### clf_plugin_api — 插件 ABI

- `CLFPluginApi.hpp`：C 工厂符号 + 纯虚接口 + POD 服务表 + 版本化（禁 STL/异常/RTTI 跨边界）
- `CLFToolApi.hpp`：工具插件域（元数据 POD + 调用回调 + `ICLFToolProvider`）
- `CLFFileService.hpp`：文件能力域（回调推送模式）

### CLFPlugins — 生产插件（一 DLL = 一能力域）

| 目录 | 产物 | 工具 |
|------|------|------|
| `FileOps/` | `tools.fileops.dll` | `read_file` / `write_file` / `edit_file` / `list_directory` |
| `Command/` | `tools.command.dll` | `execute_command` |
| `Search/` | `tools.search.dll` | `search_content` |
| `Web/` | `tools.web.dll` | `web_fetch` |

新增插件 = 新目录 + 自己的 `CMakeLists.txt`（`clf_add_plugin`）+ `CLFPlugins/CMakeLists.txt` 加一行，主 CMake 不随插件增删改动。

### clf_network — 通信层

- `CLFHttpClient`：封装 cpp-httplib，同步 POST + SSE 流式 POST（跨 chunk 行缓冲）；唯一 `Content-Type` 来源 = `Post` 的 content_type 参数（v0.10.1 重复头 415 修复）
- `CLFThinkingIndicator`：思考计时指示器
- `ICLFHttpClient`：传输接口（qa mock 注入点）

### clf_tui — 终端界面（FTXUI v7）

| 组件 | 职责 |
|------|------|
| `CLFRepl` | 主循环编排（run/render/生命周期装配）、任务面板行构建、总线/适配器/Writer 装配 |
| `CLFReplView` | 渲染器（内容区 / 状态行 / 滚动 / 待办面板） |
| `CLFInputHandler` | 输入事件处理（提交 / 快捷键 / 拖选 / 历史导航） |
| `CLFTerminal` | `ICLFOutput` 四窄接口实现（内容 / 进度 / 交互 / 辅助） |
| `CLFTerminalEventAdapter` | 事件总线订阅者 → 渲染（装饰文案、状态行计时、confirm 转发、History 重放） |
| `CLFScrollView` / `CLFSelectionModel` | 滚动视口 / 选区状态机与提取（松手自动复制） |
| `CLFPasteCoalescer` | 粘贴事件突发合并（防注入自动提交） |
| `CLFAnsi` / `CLFAnsiParser` | ANSI 转义着色与解析 |
| `CLFAsyncSubmit` | 异步提交（回合工作线程） |
| `CLFCommandDispatcher` / `CLFCommands` | 斜杠命令分发与实现（/help /clear /exit /resume /mode /plugin /context /skill …） |
| `CLFConfirmBar` / `CLFTipsBar` | 确认条 / 提示条 |
| `CLFClipboard` | 剪贴板（Win32 / OSC52 兜底） |

## 4. 数据流

```
用户输入 ──► CLFRepl / CLFInputHandler ──► CLFAgentLoop::runTurn
                                              │
                    ┌─────────────────────────┼─────────────────────────┐
                    ▼                         ▼                         ▼
          buildChatRequest            CLFToolExecutor            事件发布 CLFEventBus
          (CLFProtocolAdapter)        (CLFToolScheduler)                │
                    │                         │                ┌────────┴────────┐
                    ▼                         ▼                ▼                 ▼
             CLFHttpClient            本地 shell / 文件     TUI 订阅者      CLFSessionWriter
             (SSE 流式)               / 搜索 / 网页抓取      (渲染)          (jsonl 落盘)
                    │                         │
                    └────── tool_calls ───────┘
```

工具结果回填 `CLFContext` → 下一轮请求；`seq` / `turnId` / `callId` / `requestId` 为事件稳定关联键。

## 5. 关键设计决策

| 决策 | 说明 |
|------|------|
| 事件总线唯一通道 | AgentLoop 只生产、总线分发、前端订阅；TUI 与落盘互不干扰；新 UI 以 `CLFEvents.hpp` 为合同接入 |
| 协议独立类 | `CLFProtocolAdapter` 只管 JSON 格式，AgentLoop 只管编排（SRP） |
| 配置驱动 | 行为参数全部来自 `agent_settings.json`，零硬编码 |
| 流式/同步 | `config.stream` 切换，同一 tool-calling 循环复用 |
| 安全四模式 | 读永不限制，写/命令按模式放行/阻断/确认；危险命令强制确认（不受模式影响） |
| 工具并发 | 读类工具并行、写类与命令串行、确认逐个弹；`max_parallel_tool_calls` 可退回串行 |
| 取消通道 | ABI v2 `interruptFlag` + 检查点 + Job Object 杀进程树；ESC 中断 ≤1s 且无残留 |
| 会话落库 | Writer 订阅事件"产生即存盘"；event_log 为工具痕迹权威，resume 据此重放 |
| System Prompt | 模板文件（可编辑）→ 动态上下文 → 项目规则 → L1 宪法 + Skills → Token 预算，合成单条 system 消息 |
| 路径统一 | 所有路径基于项目根目录（`findProjectRoot`），文件工具默认限工作区内 |

## 6. 扩展性设计

- **新工具**：优先做插件（新目录 + `clf_add_plugin` + 一行注册）；必须进 core 的用 `registerBuiltinTools` 静态注册
- **新 UI**：订阅 `CLFEventBus`（协议头即合同），实现 `ICLFOutput` 或直接消费事件
- **新协议**：`CLFProtocolAdapter` 内加方法（如 Responses API），不影响调用方
- **新模型 Provider**：只改 `connection.base_url` + `model`
- **新知识规则**：往 `data/skills/` 放 `.md` 文件即可
