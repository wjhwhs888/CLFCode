# CLFCode 配置文件说明

`agent_settings.json` 是 CLFCode 的运行时配置文件，遵循 DeepSeek Chat Completions API 规范。

API Key **严禁**提交到 Git。推荐通过环境变量注入：`set CLF_API_KEY=sk-xxx`

---

## 配置结构

```
{
    "connection": { ... },       // 连接认证
    "chat_completions": { ... }, // 对齐 DeepSeek API 参数
    "agent": { ... },            // Agent 自身行为
    "logging": { ... }           // 日志
}
```

---

## 一、connection — 连接认证

连接信息。换模型/换 Provider 时通常只改这里。

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `base_url` | string | `https://api.deepseek.com` | API 服务地址，末尾不带 `/`。例如切换到 OpenAI：`https://api.openai.com` |
| `api_key` | string | `""` | API 密钥。**留空**，通过环境变量 `CLF_API_KEY` 注入。本地测试可临时填写，但切勿提交 Git |

---

## 二、chat_completions — Chat API 参数

完全对齐 [DeepSeek Chat Completions API](https://api-docs.deepseek.com/api/create-chat-completion) 参数。

### 核心参数

| 字段 | 类型 | 默认值 | DeepSeek 参数 | 说明 |
|------|------|--------|:---:|------|
| `model` | string | `deepseek-v4-flash` | `model` | **主模型**。V4 Flash 正式版（284B），Agent 能力已超越 V4 Pro Preview。Pro 正式版发布后建议切回 |
| `sub_model` | string | `deepseek-v4-pro` | — | **副模型**（CLF 自定义）。用于轻量任务。Pro 正式版发布后可再切 Flash 作副模型 |
| `max_tokens` | int | `8192` | `max_tokens` | 单次响应最大输出 token 数。V4 模型上限 384K。Coding 场景 8192 已够用，长文本生成可调大 |
| `temperature` | float | `0.0` | `temperature` | 采样温度，范围 0.0~2.0。**0.0 = 确定性输出**（推荐 coding 场景），值越大越随机（创意写作可调到 0.7~1.0） |

### 采样控制

| 字段 | 类型 | 默认值 | DeepSeek 参数 | 说明 |
|------|------|--------|:---:|------|
| `top_p` | float | `1.0` | `top_p` | Nucleus sampling 阈值，范围 0.0~1.0。1.0 表示考虑所有 token，0.1 表示只考虑概率最高的前 10%。**建议与 `temperature` 二选一调整**，不要同时改 |
| `frequency_penalty` | float | `0.0` | `frequency_penalty` | 频率惩罚，范围 -2.0~2.0。**正值**：降低已出现 token 的概率，减少字面重复。**负值**：增加重复概率。代码生成不推荐使用 |
| `presence_penalty` | float | `0.0` | `presence_penalty` | 存在惩罚，范围 -2.0~2.0。**正值**：鼓励讨论新话题，适用于 brainstorm 场景。**负值**：倾向重复已提过的话题 |

### 输出控制

| 字段 | 类型 | 默认值 | DeepSeek 参数 | 说明 |
|------|------|--------|:---:|------|
| `stop` | array | `[]` | `stop` | 停止序列。模型生成遇到数组中任一字符串时立即停止，该字符串不会出现在输出中。最多 16 个。空数组 = 不限制。例如 `["```"]` 可防止代码块未闭合 |
| `response_format` | string | `text` | `response_format` | 输出格式。`"text"`：普通文本（默认）。`"json_object"`：强制 JSON 输出（**需要 prompt 中明确要求 JSON**，否则 API 报错） |
| `stream` | bool | `false` | `stream` | 是否启用 SSE 流式输出。当前默认 `false`（同步模式），流式响应功能实现后改为 `true` |
| `thinking_level` | string | `max` | — | **思考模式等级**（CLF 自定义）。`off`：不思考。`low` / `medium` / `high` / `max`：思考深度递增。当前仅 `deepseek-v4-pro` 模型支持 |

---

## 三、agent — Agent 行为参数

CLFCode 自身的运行行为参数，**不传给 API**。

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `max_context_window` | int | `1048576` | 上下文窗口大小（token 估算值）。1048576 = 1M。超出部分自动截断（保留最新消息） |
| `max_tool_call_iterations` | int | `16` | 单轮对话中 tool-calling 最大循环次数。防止模型持续请求工具形成死循环 |
| `max_parallel_tool_calls` | int | `10` | 工具并行执行上限。模型一次请求多个工具时，读取类工具最多同时执行该数量；`1` = 完全串行（退回旧行为，安全阀） |
| `context_compression` | bool | `false` | 是否启用上下文压缩。`true`：当上下文接近窗口上限时，调用 `sub_model` 对历史消息进行摘要压缩（**功能待实现**） |
| `max_response_delay_sec` | int | `300` | 单次 API 请求最大等待时间（秒）。300 = 5 分钟。超时后返回错误信息 |
| `command_default_timeout_sec` | int | `120` | execute_command 默认超时（秒）。模型未传 `timeout` 参数时使用；对齐 Claude Code Bash 的 2 分钟默认 |
| `command_max_timeout_sec` | int | `600` | execute_command 超时上限（秒）。有效超时 = min(模型请求值, 上限)。与 `max_response_delay_sec` 是不同故障域（一个管"跑命令"，一个管"等模型响应"） |
| `background_command_max_active` | int | `4` | 同时运行的后台 shell 任务上限（clamp 1–16）；超出时 `run_command_background` 拒绝启动。不含前台 `execute_command` |
| `background_command_auto_wake` | bool | `true` | 后台任务完成/失败后是否默认自动开新回合处理结果；会话内 `/background on|off` 可临时切换，不写回配置 |
| `background_command_max_runtime_sec` | int | `0` | 后台任务自动超时（秒）。`0` = 不自动超时（仍可 `/background kill`、退出清理）；`1–3600` 超时杀进程树并报失败，不继承前台 `command_*_timeout_sec` |
| `background_command_max_output_bytes` | int | `262144` | 后台命令每条输出流（stdout/stderr 各一份）保留上限（clamp 4KiB–1MiB）；超限保留头尾、中段标记省略，并置 truncated |
| `background_command_result_max_chars` | int | `4000` | 后台任务完成通知正文上限（clamp 256–32768）；超出按头 60%+尾 40% 截断（UTF-8 安全）。通知是给模型的系统通知，不是用户输入 |
| `subagent_max_active` | int | `2` | 同时存活的子代理上限（1–4 钳制）；与工具并行上限独立 |
| `subagent_max_depth` | int | `1` | 子代理最大深度；`1` = 禁止孙代理（子代理不再注册 subagent 工具） |
| `subagent_auto_wake` | bool | `true` | 子任务完成/失败后是否自动合成新回合处理结果；会话内 `/subagent on|off` 切换不写回配置 |
| `subagent_result_max_chars` | int | `4000` | 子任务结果/通知正文上限；UTF-8 安全按头 60%+尾 40%+截断标记，完整过程只在子会话文件 |
| `interaction_language` | string | `zh-CN` | 默认交互语言。用于 system prompt 中的语言指令，指导模型用目标语言回复 |
| `security_mode` | string | `auto` | 安全模式：`auto`（全放行）/ `analyze`（写/命令阻断）/ `edit`（写/命令确认）/ `manual`（每步确认）。运行时可用 `/mode` 切换 |
| `image_input` | bool | `true`（模板；字段缺失时代码兜底 `false`） | 会话图片输入开关的启动默认值：模板默认 `true`，启动即可用（仍受模型视觉能力限制）；显式 `false` 或缺失兜底时需用 `/vision on`；运行时切换只影响当前会话、不写回配置 |
| `vision_models` | array | `[]` | 支持图片输入的模型名白名单（忽略大小写精确匹配）；另对名称含 `flash`（忽略大小写）的模型有兼容兜底；不在此列且不含 flash 的模型会软跳过图片 |
| `image_history_rounds` | int | `3` | 发送历史图片时仅保留最近 N 个用户回合内的图片，更早图片在发送副本中替换为文字占位（原会话记录不改）；`<=0` 视为不再回看历史图片 |

---

## 三·CUA — computer_use 参数

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `enabled` | bool | `true`（模板；字段缺失时代码兜底 `false`） | 仅解锁 CUA 能力，不会自动开启会话；仍须交互会话内显式 `/computer on` 并逐次确认。模板默认 `true`，显式 `false`/缺失兜底/类型非法均保持关闭；非法已存在值会 warn 一次 |

使用步骤：

1. 确认使用支持视觉的模型并开启图片输入（`agent.image_input: true`，或会话内 `/vision on`）。
2. 在交互会话执行 `/computer on`；`/computer status` 查看状态/观察/拒绝计数，`/computer off` 关闭。非交互 one-shot 无确认条，默认拒绝 CUA 动作。
3. 模型用 `computer_list_windows` 找到目标窗口，再调用 `computer_screenshot`。截图和点击/滚动/输入文本/按键默认由你逐次确认；可选「本次允许」「确认，本会话此类不再询问」「拒绝」，第三项按当前窗口 token+动作类型仅在内存当前会话免人工确认（其他动作/窗口仍确认）；允许动作后须重新截图，`dispatched_unverified` 只表示已派发、不代表成功。`/computer trusts` 查看授权，`/computer reset` 清空授权（不关闭 CUA）。
4. 确认条显示时：Enter 确认当前选中项；Esc/Ctrl+C 拒绝并中断 Agent（拒绝或 60 秒超时→`CUA_ACCESS_DENIED`，该窗口 token 被拉黑直到重新列出窗口；Esc 还会取消已允许的在途尝试）；**F12** 取消当前待确认动作或已开始的输入尝试→`CUA_CANCELLED`，不增加 denied、不拉黑 token。
5. 仅适合可接收窗口消息的常规 Windows 窗口；不支持组合键/修饰键、IME、emoji，不保证 WinUI/UWP、提权窗口或安全桌面。屏幕内容可能含敏感信息，确认前核对窗口，勿输入密码、验证码或密钥。

---

## 三·UI — ui 参数（界面显示；先行版说明）

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `render_mode` | string | `auto` | `auto`（交互 TTY→rich，否则 plain）/ `rich` / `plain` / `legacy`。**当前实现状态**：rich 已接入 FTXUI 新视图（用户/助手/工具卡/Ctrl+O/`/tasks`/ActivityBar/F2）；`legacy` 保持旧界面；`plain` 的新行式 renderer 尚未接线（仍走旧路径），非 TTY/管道 one-shot 输出不受此配置影响。非法字符串回退 `auto` 并启动 warn 一次 |
| `color` | string | `auto` | `auto`（交互 TTY 且无 `NO_COLOR` 时启用）/ `always` / `never`。非法字符串回退 `auto` 并 warn。rich 下 Success/Added 绿、Warning 黄、Error/Removed 红、Muted/Context 灰受控 SGR；颜色主题/浅深自适应尚简。**已知边界：`never`/colorEnabled=false 只关闭新 rich view tone 并改用 ASCII 前缀，既有 FTXUI banner/状态栏等显式着色控件仍可能有颜色（非整屏单色）；`always` 已真机：无 NO_COLOR TTY→`color=on`/绿色 ✓；NO_COLOR 非空→仍 `color=off`/ASCII 无绿（NO_COLOR 优先）** |
| `activity_bar` | bool | `true` | rich 视图在存在 active 子代理/后台任务时是否显示 `⚡ 子代理 N · 后台任务 M  F2 查看` 条；`false` 仅隐藏该摘要条，F2 面板与 `/tasks` 仍可查看同一 active 快照。仅 rich 生效；legacy/plain 忽略。**进度边界（2026-12-16 Round47）**：已批准的只读 observer 已接入真实 subagent AgentLoop→Manager→Activity：F2/`/tasks` 可显示真实 phase、单工具批次的当前工具名/0-of-1→1-of-1 步、1-based 轮次、最近活动；tokens 运行中恒未知省略；多工具批次已由Round61 scheduler实际handler started/finished驱动：currentStep仅实际运行中工具名、completed/total逐工具更新（自动Exclusive2工具0/2→1/2→2/2与真实并行peak2/completed非递减；Round68真实subagent一次响应两工具F2目击`1/2步·执行工具execute_command`）；BackgroundShell 仍无 progress；类型化 subagent 完成通知 tap（Round48）已接入：rich 完成/失败/取消终态生成独立 SubagentNotice（`✓/✗/⏹ 子任务结果 · 名称 · 状态 · 耗时 · 完态tokens/正文`，稳定 noticeId），不受 autoWake on/off影响，rich抑制 legacy `⤷`重复行；legacy/plain输出不变。真机 Completed 已测：NO_COLOR on/off + color=on（Round49标题Success绿、正文显式Muted灰，修复前正文继承绿色；autoWake off后下次用户输入仍交付pending已真实答出标记）；Round50真机 Cancelled color-on：`/subagent kill <id>` 后 `⏹ 子任务结果 · cancelcheck · 已取消 · 29s` Warning黄 + Muted正文`已取消(kill)`，无legacy重复，无父自动答复，活动条消失。Round51真机真实空回答→Failed：NO_COLOR `[FAIL] 子任务结果…失败·1s`+诊断，color-on红`✗`标题+灰诊断，无legacy重复；Round52真机两并发Completed（默认maxActive2、autoWake off、NO_COLOR）：ActivityBar2→1→0，typed按实际完成顺序各自显示无重复无legacy双打。Round53 temp `subagent_max_active=4`/autoWake off真机3条Completed并发：ActivityBar子代理3、F2真实三行progress按start升序（execute_command/第1轮/0-of-1/各自最近活动）、三条typed按完成C→A→B无重复无legacy、F2归空。4条/真实8行溢出/混终态/resume/重试/压力等未真机 |
| `verbose` | bool | `false` | rich 调试模式：非用户/助手块实时内联已净化的 `copyText` 安全明细（不改变用户/助手紧凑投影，与 Ctrl+O 同开不重复）。启动期布尔，非运行时热切换；当前明细：read_file 成功为 `content (N 行):`+净化正文，execute_command 为 `stdout/stderr (N 行):` 文本分区，web_fetch 成功为 `http N`/`body (大小):`+实际接收文本（二进制省略、截断/空标注、不展示 headers），写操作成功为后端预览文本，detailed/verbose 中 Added 行绿、Removed 行红、摘要/context 灰（真实 color on 已见；仍是预览文本样式透传，非完整 DiffCard 阈值/折叠/交互），其余/失败仍原始安全 summary fallback；成功 execute_command 默认浅色摘要预览最多4个非空 stdout 行（Muted，用户2026-12-17修订8→4），超出显示`… +N 行 · Ctrl+O 展开`；Ctrl+O/verbose详情完整分区且去重（≤2短stdout旧去重保留，3–8行仅详情一处），失败默认仍前3行Error诊断/超出折叠；尚无最终完整详情/专用复制/锚定；legacy/plain 忽略 |

- 缺 `ui` 节/字段保留默认（等价上表）。UI 配置只影响显示，不写会话/模型上下文。
- `Ctrl+O`（rich）：同一 ViewStore compact/detailed 投影切换；`F2`（rich）：Active 任务面板；`/tasks`：只读同投影命令。三者不自造状态/终态，活动源为真实 SubagentManager + BackgroundShellManager；真实 subagent 只读 progress observer 与类型化终态通知 tap 已接入（详见上表/最新报告，运行中tokens未知等边界仍在）。
- **默认主显示区降噪（rich compact）**：成功的低信号内部簿记 `todo_write`/`compress_context` 不追加独立工具卡（运行中/成功安静；失败/取消等异常必显），业务待办条仍显示；按 `Ctrl+O` 详细视图或 `ui.verbose=true` 仍可审计这些调用。`subagent` 标题只显示 `description` 短标签，不把 `prompt`/原始 JSON 搬进主显示区；未知工具原始对象无安全标量时只显示工具名。`todo_write`成功在Ctrl+O/verbose的详情由后端规范化todos生成`已完成/进行中/待办 · 内容`人话状态行（最多50项，超出提示另有N项），默认仍隐藏该工具卡；其它原始审计文本未做二次美化。
- **助手正文默认完整换行**：rich助手最终答复即使默认compact也按终端显示宽度自动换行，不再单行`…`截断丢尾，Ctrl+O/verbose同样完整无损；用户回显、工具标题/摘要仍保持紧凑省略。只改显示，不改原文/copyText。
- **助手Markdown轻量显示降噪**：rich最终答复显示时去ATX标题前导`#`、成对`**`粗体星号、成对内联反引号外壳（内容保留）；简单管道表去外围`|`/`---|---`分隔噪声并以`列  │  列`显示、表头Muted；围栏代码块/未闭合星号/`__`标识/转义`\|`/围栏内伪表不改。仅显示副本，copyText/原文/模型输入/落库保留。并非完整Markdown富文本，无新增粗体/颜色/链接/动态列宽渲染。
- **安全输入范围按需审计**：默认compact只保留短摘要/统计，不显示完整输入；按Ctrl+O详细或`ui.verbose=true`时在同卡以Muted `输入:`显示：execute_command完整command；search_content的pattern/directory/fileTypes；read_file的path/offset/limit；list_directory的path；echo的message；web_fetch仅METHOD url并显式提示headers/body不显示（不泄凭据/载荷）。总限2KiB、超限明示截断、多行对齐自动换行；subagent prompt/CUA/未知工具不填。`Ctrl+O`的search_content/list_directory详情用后端已解析明文content按真实行显示（不再铺转义raw JSON），默认compact仍只标题统计。
- **工具卡三层呈现（用户2026-12-17确认样式）**：rich终态工具卡①上方明亮中性主命令/动作行`⚙ <tool> <target>`；②其下绿色✓/红色✗等结果状态行（保留退出码/耗时/行数/命中/增删等摘要）；③再下方Muted灰浅色摘要预览（如execute_command成功stdout前4行；diff按原有带行号预览和语义色）。超出每块摘要预算显示Muted `… +N 行 · Ctrl+O 展开`，详细/verbose展开完整内容不重复；运行中只显示动作行；ASCII无色为`[tool]`。旧事件/旧块无动作字段保持原单行兼容。
- **execute_command 紧凑耗时**：默认 rich 工具标题在后端实测耗时已知（≥0ms）时追加 `· 1.4s`/`· 42ms` 等短字段，成功按退出码→耗时→行数/无输出排列；失败/取消实际耗时已知也显示；未知/fallback不造、不加行。其它工具未显示耗时。
- **默认rich小diff高信号**：成功写操作且后端完整计数/着色样式对齐、总改动≤24、预览已含全部+/-改动时，默认compact直接显示diff摘要（跳过与标题重复的灰色统计）；按后端**原预览文本/原行号**显示，保留红绿tone（如`2 + BETA`绿、`2 - beta`红、`1   alpha`灰）；用户2026-12-17明确撤回无行号新样式、恢复还原。detailed/verbose同原文编号。大diff>24、截断、样式缺失或预览漏改动仅显示标题统计。仍非完整DiffCard（>24折叠/hunk导航/60行预算/锚定未做）。
- **输入框长文本软换行（用户2026-12-17修订）**：仅显示层按终端显示宽（预留1列给尾部光标，CJK宽字符aware）把长单行拆成多显示行，完整可见尾部/光标，不再只剩一行`…`；输入模型仍原`inputText`/cursorPos字节，不插入实际换行/不改变提交内容。超宽的显式多行同样软折；未超宽用FTXUI原生渲染；软折模式光标跟随显示行，布局纯函数由qa_CLFInputWrap复验。
- **rich 思考行按需显示**：默认 compact 不绘制 `Thought for…` 摘要/推理片段以减少主显示噪声；按 `Ctrl+O` 详细视图或 `ui.verbose=true` 时显示并自动展开已有思考快照，显式 `Ctrl+T` 在 compact 也强制可见；legacy 非 rich 保持旧行为。仅门控绘制，不改模型推理、快照、落库或脱敏内容；模型写在最终答复正文里的推理属于答案正文，不会被裁剪。

---

## 四、logging — 日志参数

| 字段 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `level` | string | `info` | 日志级别：`debug` / `info` / `warn` / `error`。低于该级别的日志被丢弃 |
| `file` | string | `doc/log/clf_agent.log` | 日志文件路径。相对路径基于项目根目录，自动创建父目录 |
| `console` | bool | `false` | 是否同时输出到控制台。默认 `false`（避免干扰 REPL 交互） |

---

## 五、环境变量覆盖

以下环境变量优先级**高于**配置文件，用于 CI/CD 或容器化部署：

| 环境变量 | 覆盖字段 | 示例 |
|----------|---------|------|
| `CLF_API_KEY` | `connection.api_key` | `set CLF_API_KEY=sk-xxx` |
| `CLF_API_BASE_URL` | `connection.base_url` | `set CLF_API_BASE_URL=https://api.openai.com` |
| `CLF_MODEL` | `chat_completions.model` | `set CLF_MODEL=deepseek-v4-pro` |

---

## 六、完整示例

```
{
    "connection": {
        "base_url": "https://api.deepseek.com",
        "api_key": ""
    },
    "chat_completions": {
        "model": "deepseek-v4-pro",
        "sub_model": "deepseek-v4-pro",
        "max_tokens": 8192,
        "temperature": 0.0,
        "top_p": 1.0,
        "frequency_penalty": 0.0,
        "presence_penalty": 0.0,
        "response_format": "text",
        "stop": [],
        "stream": false,
        "thinking_level": "max"
    },
    "agent": {
        "max_context_window": 1048576,
        "max_tool_call_iterations": 16,
        "max_parallel_tool_calls": 10,
        "context_compression": false,
        "max_response_delay_sec": 300,
        "command_default_timeout_sec": 120,
        "command_max_timeout_sec": 600,
        "background_command_max_active": 4,
        "background_command_auto_wake": true,
        "background_command_max_runtime_sec": 0,
        "background_command_max_output_bytes": 262144,
        "background_command_result_max_chars": 4000,
        "subagent_max_active": 2,
        "subagent_max_depth": 1,
        "subagent_auto_wake": true,
        "subagent_result_max_chars": 4000,
        "interaction_language": "zh-CN",
        "security_mode": "auto",
        "image_input": true,
        "vision_models": ["deepseek-flash"],
        "image_history_rounds": 3
    },
    "computer_use": {
        "enabled": true
    },
    "ui": {
        "render_mode": "auto",
        "color": "auto",
        "activity_bar": true,
        "verbose": false
    },
    "logging": {
        "level": "info",
        "file": "clf_agent.log",
        "console": false
    }
}
```

---

## 七、切换其他模型 Provider

CLFCode 的协议适配器输出 OpenAI 兼容格式。切换到兼容 Provider 只需修改 `connection`：

**OpenAI：**
```
"connection": {
    "base_url": "https://api.openai.com",
    "api_key": ""
}
```

**其他兼容服务（Ollama / vLLM / 等）：**
```
"connection": {
    "base_url": "http://localhost:11434",
    "api_key": "not-needed"
}
```

> `chat_completions.model` 改为对应 provider 的模型名即可。

---

## 八、System Prompt 模板

`system_prompt_template.md` 是 System Prompt 的可编辑模板文件。CLFCode 启动时读取该文件，将其中的 `{{变量}}` 替换为运行时值后注入模型。

**可用变量**：

| 变量 | 说明 |
|------|------|
| `{{model_name}}` | 当前使用的模型名 |
| `{{interaction_language}}` | 交互语言（如"中文"） |
| `{{os_info}}` | 操作系统信息 |
| `{{project_context}}` | Git 状态 + 项目规则 |
| `{{skills}}` | L1 宪法 + 已加载的 L2/L3 skill |

**降级策略**：如果模板文件缺失或读取失败，使用内置默认模板（行为与 v0.1.4 一致）。

---

## 九、项目规则文件（PROJECTRULES.md）

CLFCode 启动时会检测工作目录下的项目规则文件，并注入到 System Prompt 中。

**检测优先级**：
1. `$WORKSPACE/PROJECTRULES.md` — 推荐使用（`/init` 命令自动创建）
2. `$WORKSPACE/CLAUDE.md` — 兼容 Claude Code 项目规则

**篇幅建议**：规则文件随每轮对话注入，建议控制在 **128 行**以内（约 5000 字符）。超出部分会被截断。

PROJECTRULES.md 模板可通过 `/init` 命令生成。CLAUDE.md 仅作为兼容性 fallback，不推荐直接使用。
