状态：已批准

# 设计-CUA 电脑自动操作（第一批：受控观察 + 基本输入）

- **状态**：**已批准 v1.1（2026-12-15，经独立复查与批准前复核修订）**，2026-12-15 用户授权复核后批准；**执行状态（2026-12-15）：C-low/C-high 已完成接入、构建、自动化/LIVE/人工 smoke 验证并由用户签收 PASS，随 v0.11.0 发布；本设计正文保留为已批准历史方案。** v1.0 的未决/冲突及处置见 §十一。
- **上游依据**：`.dsh/plans/analysis/分析-CUA电脑自动操作.md`（2026-12-15 已批准，D1-D8 按建议值锁定；D5 经用户 2026-12-15 批准收窄：首批 `press_key` 仅单键、无组合键）。
- **范围**：给 CLFCode 产品新增 Windows 电脑自动操作能力。外部已启用的 CUA 只是可选验收助手，不是本设计的产品依赖或被测对象。
- **依赖**：多模态图片输入底座 `设计-多模态图片输入.md` **v2.4（2026-12-15 已批准，尚未编码）** 新增的 CUA 接入合同（`CLFImageRef` 来源、硬门禁、一次性发送、成功请求清单回调）。helper/protocol/Manager 可独立开发；产品级截图接入与 E2E 必须等它落地。
- **测试方案**：`.dsh/plans/test/测试-CUA电脑自动操作.md` v1.1 **已批准**（随设计同步修订，方案模板）；本文件的内建检查点不是正式测试计划。**执行结果与签收证据见 `.dsh/CUA-C-low-验证报告.md`、`.dsh/CUA-C-high-进度报告.md`、`.dsh/CUA-LIVE-验证报告.md` 及 `.dsh/plans/test/screen/图*.png`；原93项编号未逐项回填本模板。**

---

## 一、范围与已锁定决策

| 项 | 本设计落法 |
|---|---|
| 平台 | Windows 10/11 交互式桌面，首版 MSVC x64 构建与验证；helper 与 CLFCode 同架构。macOS/Linux 不编译此能力 |
| 形态 | core 内受控 CUA 管理层 + 独立 `CLFCuaHelper.exe`；首版不做工具插件，不改 `CLFPluginApi` ABI |
| 总开关 | 配置 `computer_use.enabled=false`。配置只解锁能力；每个新/恢复会话仍从 `Off` 开始，必须用户 `/computer on` |
| 模型前提 | `m_imageInputAllowed` 为真（当前模型支持图片且会话 `/vision on`），否则不开启；截图复用多模态图片通道与预算 |
| 首批能力 | `computer_list_windows`、`computer_screenshot`、`computer_click`、`computer_scroll`、`computer_type_text`、`computer_press_key`。仅窗口定向消息，不移动真实指针、不抢焦点 |
| 截图留存 | CUA 截图**一次交付**：只在一个成功模型请求中发送一次，不能靠历史 3 轮重发；一次交付后才武装观察，动作/批次结束即失效 |
| 首版明确不做 | 系统级 SendInput、显式按下/抬起、拖动、悬停、剪贴板粘贴、启动/激活/恢复/移动窗口、UI Automation 语义树、OCR、子代理继承、持久授权、其他平台；**修饰键组合/快捷键（2026-12-15 用户批准收窄 D5，后置另立设计）** |

> D4「系统输入默认禁止」在首批的落实方式是：**根本不暴露系统输入选项**，helper 只报告 `input_routes:["window_messages"]`。将来引入系统键鼠必须单独修订设计（总开关默认 false、用户活动检测、急停、输入释放协议另验），不能只加一个参数就打开。

---

## 二、总体架构与装配

```
CLFCode 主进程
├─ main：配置 → AgentLoop → CUA Manager；把非拥有指针交给注册/TUI；显式 shutdown
├─ CLFTUI：CLFInputHandler（busy/确认条之前识别急停）
│         CLFCommands（/computer）；CLFReplView 状态指示（Manager→TUI 回调）
├─ clf_core：CLFComputerUseManager（唯一授权/状态权威）
│     会话状态 · 逐次窗口确认/denied · 单活动观察状态机 · generation · gate
│     CLFToolExecutor.prepare 的 ComputerUse 专用分支；PreparedCall 携带 Attempt
├─ clf_tools：6 个 computer_* 工具（薄 schema/handler，经 Manager）
└─ clf_cua：CLFCuaClient（CreateProcessW/Job/匿名管道/帧/取消/超时）
        │ 仅父子可访问的 stdio 管道
        ▼
   CLFCuaHelper.exe（独立进程；不链 core/tui/network/plugin_api）
        Win32 窗口/客户区截图 · 同步窗口消息 · PNG/缩放/清理 · 桌面状态
```

- `CLFComputerUseManager` 是唯一授权/状态权威。helper 的第二层目标/参数校验是防御，不是权限来源。`CLFTools` handler 只转调 Manager 与拼 JSON，不直接启动进程、不直接发窗口消息、不持有裸 HWND。
- 首版一个 Manager、一个 helper、一条连接、**一个在途普通操作**（另允许一个并发 cancel 控制帧，见 §六）。所有 `computer_*` 工具 `m_isConcurrencySafe` 为空（独占）。
- **装配**：`main` 在 AgentLoop 之后构造 Manager（回调捕获 `&agent` 查询视觉门禁与当前模型），调用 `agent.setComputerUseManager(&manager)`，再 `registerComputerUseTools(agent, manager)`（或由 `registerBuiltinTools` 的默认空参数扩展）。Manager 生命周期覆盖 AgentLoop/Tools/TUI；`CLFRepl` 构造参数增加非拥有 Manager 指针传给 Dispatcher/InputHandler/View。非交互模式不构造/不注册 CUA，Manager 拒绝。`main` 退出前显式调用 Manager `shutdown()` 并等待有界收尾；不在静态析构中做线程 join。
- **TUI 状态**：不向 `CLFEvents.hpp` 增加事件、不修改协议枚举/`qa_CLFEvents`。Manager 持锁保护 `UiSnapshot{state,generation,reasonCode,observationState,deniedCount,revision}`；`generation` 每会话状态代递增，`revision` 每次成功发布快照单调递增。状态变化后释放锁再调用 Repl 安装的线程安全快照回调（只保存快照并触发 FTXUI 刷新，不直接做 I/O）。渲染读快照，旧 `revision` 的回调不能覆盖新状态。工具显示仍走既有 `ToolStarted/ToolFinished`。

### 2.1 目录与目标（新增文件均带 CLF 前缀）

| 位置 | 内容 |
|---|---|
| `src/CLFComputerUse/CLFCuaTypes.hpp` | DTO、状态/结果枚举、错误码、上限（只依赖标准库） |
| `src/CLFComputerUse/CLFCuaProtocol.hpp/.cpp` | 帧编解码、字段白名单校验；宿主/helper 共用 |
| `src/CLFComputerUse/CLFCuaClient.hpp/.cpp` | 宿主子进程、Job、管道、读线程、普通/控制帧、超时取消（Windows 实现，非 Windows stub） |
| `src/CLFCore/CLFComputerUseManager.hpp/.cpp` | 会话状态机、逐次窗口确认/denied、观察状态机、generation、gate、结果映射 |
| `src/CLFTools/CLFComputerUseTools.hpp/.cpp` | 六工具 schema/描述/handler，配置允许时注册 |
| `src/CLFCuaHelper/CLFCuaHelperCore.hpp/.cpp` | 可链接的纯逻辑：截图缩放/1024档阈值/4MiB判定、坐标 floor 映射与边界、消息计划/事件数；只依赖标准库/`clf_types`，供 helper 与 qa 共用 |
| `src/CLFCuaHelper/`（其余） | `CLFCuaHelper.exe`：协议主循环、窗口验证、截图/PNG、同步输入；只链 helper_core/协议/Win32/COM 系统库 |
| 现有 `CLFConfigLoader`/`CLFTypes.hpp` | 解析 `computer_use.enabled` 默认 false；`CLFToolRisk` 末尾追加值；不放业务代码 main |
| 现有 `CLFToolExecutor.*`、`CLFTextUtil.cpp` | ComputerUse 专用 prepare/run 分支、Attempt、结果显示；`extractKeyParam` 隐私保护 |
| `CLFCommands.*`/`CLFCommandDispatcher.*`/`CLFRepl.*`/`CLFInputHandler.*`/`CLFReplView.*` | 注入 Manager；`/computer`、急停、reset、状态显示 |
| `CLFProtocolAdapter.*`/`CLFImageInput.*`/`CLFAgentLoop.*` | 按多模态 v2.4 合同回报成功请求图片清单、一次性交付、门禁失效 |

- CMake 新增静态库 `clf_cua`（依赖 `clf_types`），`clf_core` 链它；新增静态库 `clf_cua_helper_core`（纯逻辑，不链 Win32/GUI/core）同时链入 `CLFCuaHelper.exe` 与 `qa_CLFCuaHelperCore`；`CLFCuaHelper` 独立可执行输出到 `bin/$<CONFIG>/CLFCuaHelper.exe`，与 `CLFCode.exe` 同目录。路径解析用 `CLFPlatform::executableDir()`，不查 PATH/CWD。只追加 target，不加顶层告警豁免；新增源码满足 `-Werror`。

### 2.2 可测试边界与预算单一来源（2026-12-15 批准前复核补充）

- `CLFComputerUseManager` 只依赖窄接口：`ICLFCuaBackend`（真实适配 `CLFCuaClient`；FakeBackend 脚本化 hello/list/screenshot/input 成功、失败、进度与取消并记录调用次数）、`ICLFCuaClock`（可注入单调时间与有界等待，FakeClock 由测试手动推进）、确认回调 `std::function<CLFCuaConfirmDecision(const CLFCuaConfirmRequest&)>`（Fake 立即返回允许/拒绝/超时）、以及可选的 `ICLFCuaSessionProbe`（默认读 helper/系统状态，测试注入锁屏等会话态）。这些是 core 自有 C++ 接口，不跨 DLL ABI，不加入插件 API；生产默认由 `main` 装配。
- `CLFCuaBudget` 为 `CLFCuaTypes.hpp` 的纯函数与常量：`planEvents(...)`、`helperBudgetMs(N)`、`parentWaitMs(N)`、`cancelGraceMs()`；helper 与父进程只经它计算 §6.4/§6.5 的值，禁止两处硬编码漂移。helper 是独立进程，**不得声称父进程的 FakeClock 控制了 helper 的真实 OS 定时器**：预算纯函数与 client 的等待/超时/grace 由 FakeClock 精确断言；helper 的 `SendMessageTimeoutW` 等真实时限用真实时钟的宽容上界、可控夹具、取消与 shutdown 验证。CL 系列只测宿主 client；HT 系列测真实 helper。`run` 仍为真实并发段，测试 seam 不进入公开工具/模型 schema。
- `CLFCuaClient` 另依赖可注入的 `ICLFCuaTransport/ICLFCuaProcessFactory`（打开到 helper 的读/写、等待退出、终止、取退出码）：生产工厂固定 `executableDir()/CLFCuaHelper.exe` + Job/匿名管道；测试注入 `FakeHelperTransport` 在同一线程/注入时钟下脚本化合法帧、延迟、半帧/坏帧、EOF、重复终态、缺 cancel ack、kill 结果。**生产不提供环境变量/配置覆盖 helper 路径**；Fake 只经构造注入，`qa_CLFCuaClient` 直接链 `clf_cua`，无需生成伪造可执行文件或墙钟 sleep。
- helper 的截图缩放阈值、4MiB分段重编码决策、坐标映射与消息规划必须是无 Win32 句柄依赖的纯函数，放 `CLFCuaHelperCore.hpp/.cpp` 并链入 `clf_cua_helper_core`；`qa_CLFCuaHelperCore`（新 target，`clf_add_test` 注册）直接测精确边界，不启动 GUI。`CLFCuaHelper.exe` 只负责把 Win32 调用结果喂给这些纯函数并执行副作用。HT-04 等纯函数/夹具边界测试指明该 target；真实窗口尺寸/DPI 由 HT-01/03 覆盖。

---

## 三、领域状态与授权

### 3.1 会话状态机

`CLFCuaSessionState = Disabled | Starting | Ready | Stopping | Faulted`。只有 `Disabled` 接受 `/computer on`。

| 当前 | 触发 | 新状态 | 动作 |
|---|---|---|---|
| Disabled | `/computer on` 且前置通过 | Starting | 检查 master enabled、模型视觉+`/vision on`、helper 文件存在；generation++；清旧会话内存；后台启动/hello |
| Disabled | `/computer on` 前置失败 | Disabled | config false→`CUA_DISABLED`；text-only→`CUA_MODEL_UNSUPPORTED`；vision off→`CUA_VISION_OFF`；helper 缺失→`CUA_UNSUPPORTED`；不 spawn |
| Starting | hello 版本/能力相容 | Ready | 验证 `input_routes==["window_messages"]`、protocol 匹配；无自动动作 |
| Starting | hello 超时/错误/启动失败/协议错 | Faulted | 终止并回收子进程；记录短原因；不自动重试 |
| Starting/Ready | `/computer off`、急停 F12、`/clear`、成功执行切换的 `/resume` | Stopping | 立即拒绝新调用/清待确认与拒绝记录/Close 活动观察；取消在途；后台 shutdown/必要强杀；generation++ |
| Ready | helper 崩溃/违规帧/取消确认失败后强杀 | Faulted | 在途返回见 §4；清 denied/观察；不自动重启 |
| Stopping | 关闭确认/强制终止确认完成 | Disabled | 清全部会话状态；可重新 on |
| Stopping | 无法确认终止 | Faulted | 显式错误；`/computer off`/shutdown 可再次清理到 Disabled |
| Faulted | `/computer off` | Stopping | 清理残留 → Disabled；不可直接 on |

- `/computer on` 在 UI 线程只发请求并立刻返回到 Starting；不让 UI 等 hello/子进程 join。`/computer off` 仅在空闲时可作为斜杠命令输入；执行只触发异步 Stopping。Starting/Stopping/Faulted 的工具调用统一返回 `CUA_NOT_READY`（消息说明原因）；Disabled 返回 `CUA_DISABLED`。
- **急停独立于对话提交**：`CLFInputHandler::handle` 最前面（在 busy 判断与 confirm-active 吞键分支之前）识别保留键 **`F12`（Event::F12，唯一急停键；不映射 CtrlX，避免与编辑快捷键冲突）**。触发时同步调用 `Manager::requestOff()`（同线程加锁切 Stopping、generation++、清待确认/拒绝记录、Close 观察、拒新派发），再走现有中断路径：若有活动确认则拒绝之、若回合 busy 则置 interruptFlag/中断收尾；返回已消费。它不 join、不等动作完成，后台收尾。仅在 CUA 非 Disabled 且 master enabled 时消费；否则不拦键。`/computer on` 提示明确该键仅终端内需 TUI 焦点。
- **急停边界**：F12 是终端 TUI 内的保留键，**必须 TUI 有键盘焦点**才到达（MVP 窗口定向不抢焦点，但用户或目标应用自行切走前台时需先切回终端再按）；它不是 OS 全局热键。若需要失焦也可停的全局控制面，另立设计/授权。**ESC/Ctrl+C 只中断当前回合**（现有语义），不关闭 CUA、不清 denied；被取消的在途动作按 §四报告，活动观察失效。要关闭 CUA 必须 F12 或空闲 `/computer off`。`/exit`/窗口正常退出在 UI 返回前调用同步有界 `shutdown()`；双 ESC/空闲 `/exit` 可用，busy 不直接退出。
- `/clear` 或实际切换会话的 `/resume`：对应命令先调用 `Manager::resetForNewSession()`，等价进入 Stopping 并 generation++（即使 Starting 也不得让晚到 hello 变 Ready）；完成前不能 on。`/resume` 参数无效/未执行不改 CUA 状态。`/model` 切换后每次 gate 重新读取模型能力；若模型不再支持视觉，返回 `CUA_MODEL_UNSUPPORTED`，CUA 状态可仍 ON 但观察全失效，切回需重新截图。`/vision` 开/关的实现必须调用 `Manager::onImageGateChanged(false/true)`：任一次变化都清除 Captured/Armed 观察与当前交付/批绑定；**不清内存 spent/delivered 历史**（旧 tag 失效后仍只占位，恢复视觉不能复用旧截图/旧已交付图）。`/computer on` 本身要求当前 `/vision on` 且视觉可用。
- 会话开关、denied、窗口 token、观察状态、generation **不持久化**：新会话、`/resume`、`/clear`、`/computer off`、故障、进程重启都重置。`computer_use.enabled=true` 只允许使用，不是任何窗口授权，也不自动开启；**不存在跨多次截图/动作复用的应用或窗口长期授权**。
- 子代理无 Manager/Tools；`--prompt`/`--prompt-file` 等非交互模式没有人工确认，不构造/不注册/拒绝开启，不能无人值守自动放行。以后要支持必须独立设计并获批准。

### 3.2 窗口身份与逐次确认（无长期授权）

```text
WindowToken -> RawWindow { sessionListingNonce, hwnd, pid, processStartTime, exePath(规范小写), titleSnapshot, classSnapshot }
Denied[token] // 仅拒绝记忆，不是权限；reset 清空
Observation = { state: Captured | Armed | Closed, captureId, epoch, windowToken, pngPath, shotW/H, clientW/H, dpi, requestBatch }
```

- **每次观察/每动作单独确认，无长期 grant**：`window_id` 只是定位符，不是权限能力。每次 `computer_screenshot` 都要一次新的确认「允许读取此窗口当前画面一次」；允许只消费在这次采集尝试上（无论其成功与否），下一次截图必须重新确认。每次输入动作在其 Armed 观察上单独确认「允许向此窗口发送这一次 click/scroll/输入按键」（提示动作类别，不显示 `type_text` 正文）；允许只覆盖这一次尝试，即使 helper 前置验证失败也随即消费；拒绝同样立即 Close Armed，不能换一种动作复用。同一响应批的第二次动作本来就没有 Armed，会先被 stale 拒绝（不弹确认）。授权不跨截图/动作/轮次/会话，更不会给同进程其他窗口或新开的窗口。
- 窗口列表元数据只需会话 CUA ON，不逐窗确认、不读屏幕内容。提示文案用去控制字符/截断的窗口标题、应用名、exe 路径/文件名、PID、动作类别；明确「仅此窗口、仅这一次；不会记住到下次」。超时按拒绝；拒绝/超时记该 token `Denied`，后续直接 `CUA_ACCESS_DENIED` 不再弹；`/computer off`→`on` 或新 list 重置可再询问。确认不写盘、无「永远允许」。
- confirm 等待发生在调度器串行 prepare；Manager 锁不得跨 confirm 持有。允许返回后复核 generation/token/会话/Armed 仍有效；期间 off/reset/fault/vision变化则不派发、不保留同意。确认栏不显示 `computer_type_text` 正文或 raw 参数。
- `window_id` 是某次 `list_windows` 调用生成的随机会话 nonce+序号；新的 `list_windows` 使所有旧 token 及绑定其的观察失效（模型需用新列表）。每次调用用 `(hwnd,pid,startTime)` 复核并核验真实存在/可见；pid 重用/进程重启/窗口销毁通常判 `CUA_WINDOW_INVALID` 清观察。**Win32 无法仅凭 `(hwnd,pid,startTime)` 区分同进程销毁后又复用同一 HWND 数值的新窗口**：因此系统不承诺识别这种复用为 invalid；安全保证来自不持久授权、每次确认面向当时当前窗口、Armed 只活到当次响应批。确认后到派发前同几何/同 HWND 的瞬间替换/内容改变仍属 TOCTOU 残余风险（§十），helper 再做 class/title/身份/几何复验以降低。普通/受保护/提权目标无法可靠取身份或标准权限不能操作时 `CUA_TARGET_UNSUPPORTED`，不尝试绕过。

### 3.3 观察状态机：真实看见才可行动，一次交付即作废

`Closed → (截图成功) Captured → (成功模型请求实际包含该图，且响应到达) Armed → (动作/批次结束/门禁变化) Closed`。**同一会话同时至多一个活动 CUA 观察（Captured 或 Armed）**。

1. `computer_screenshot` 本次确认通过时先 `Close` 旧观察（无论新截图最终成功否，旧图不可再用），再调用 helper 采集。成功得到新 `captureId/epoch`、PNG 路径和尺寸，状态为 **Captured**；返回 `status:"captured"` 和图片。此时所有动作仍拒绝 `CUA_STALE_OBSERVATION`。截图失败不建立观察，旧观察也已失效。
2. AgentLoop 按多模态 v2.4 合同，在**最终成功请求**（含重试/剥图后的最终体）得到完整合法 assistant 响应后，把该请求实际保留的 CUA 截图清单回调 `Manager::onImagesDelivered(manifest, responseId)`。只有清单中且仍为 Captured 的 `captureId/路径` 才转 Armed，绑定该响应即将执行的工具批 `responseId`；未包含（预算/历史/降级/失败/仅文本）永不武装。
3. Armed 仅对这次响应所产生的工具批有效。工具 prepares 串行期间可被匹配窗口的一次输入动作消耗；任何派发尝试（包括 helper 提交前验证失败）都立即 Close，不能二次使用。该响应全部工具调用结束或没有工具调用时，AgentLoop 调 `onResponseFinished(responseId)`：只 Close **仍为 Armed 且绑定该 responseId** 的观察；本工具批刚采集的 Captured（用于下一模型请求）必须保留等待交付。旧截图后来仍出现在上下文/被重发，也因 captureId 已关闭而永不重新武装。
4. CUA 截图**一次性发送**：成功交付的请求之后，AgentLoop 将该图片在 live context 标为已交付；后续 buildRequestBody 对 `tool:computer_screenshot` 只放文字占位，不再发送图片（发送失败的同次重试可重发，直到一次成功）。普通 `read_file` 图片仍按 v2.4 最近 3 轮策略，不受影响。
5. `onImageGateChanged`、模型切到非视觉、`/computer off`、reset/fault、回合结束/中断都关闭活动观察。恢复 `/vision on`/切回视觉必须重新截图。
6. 坐标系为最近返回截图的像素。helper 按 `x_real=floor(x*clientWidth/shotWidth)`、`y_real=floor(y*clientHeight/shotHeight)` 映射并验证整数/边界；必须存在 Armed 且响应窗口身份、客户区尺寸、DPI 未变。窗口只移动不使客户区坐标失效；尺寸/DPI 变即 `CUA_WINDOW_CHANGED` 并 Close。绝不猜全局屏幕坐标。
7. **`responseId` 的生成与传递（批准前复核冻结）**：`responseId` 是 AgentLoop 为每条完整合法 assistant 响应分配的进程内单调 `uint64_t`（仅内存、不复用、不持久化），不是 provider id。AgentLoop 收到该响应并取得其最终请求 manifest 后、调度该响应工具批之前，调用 `Manager::onImagesDelivered(manifest,responseId)` 并登记当前待执行批号；同一批的 `Manager::authorize(call,pc,responseId)`（或等价的 `beginResponseBatch(responseId)` 当前批号）与 `PreparedCall::m_cuaAttempt` 都携带该值。Manager 只放行 `responseId==当前待执行批` 的输入动作；`onResponseFinished(responseId)` 只接受当前批号，且只关闭绑定该值的 Armed。正常、错误、中断、异常路径都必须与之配对一个结束调用（重复调用幂等）。没有工具调用的响应也以同一 `responseId` 结束。
8. **回合终止必须关闭观察**：新增 `Manager::onTurnEnded(reason)`（reason 为 normal/error/interrupt/exception/concluded/wrapup 等闭合枚举）。AgentLoop 在 `runTurn` 的每条退出路径用 RAII/统一收尾调用它，包含正常 final、错误返回、abort/interrupt、异常重试耗尽、concluded break 与 max-iteration wrap-up；即使没有 `onResponseFinished` 或响应未完成也调用。它关闭全部 Captured/Armed、清当前批号/待确认/当前交付关联（**不清内存 spent/delivered 历史**），但 CUA 会话可仍 Ready（不等同 off）；generation 不必变，旧 `captureSeq` 不复用。只有正常响应批结束时，`onResponseFinished(responseId)` 保留本批新采集、仍等下一请求的 Captured；任何回合退出（含中断/异常）必须由 `onTurnEnded` 最终关掉它。`onResponseFinished` 的早退/异常路径也必须实际执行该状态收尾，不能只靠显式调用点。
9. **`captureSeq` 唯一性**：`captureSeq` 由 Manager 在其 generation 内严格单调、永不复用，不随 nonce、`list_windows`、成功/失败或交付重置；nonce 只用于显示与路径随机性。`CLFCuaCaptureTag{m_generation,m_captureSeq}`（两个 `uint64_t`，默认零）唯一标识该代的一张截图；一次性 sidecar 以完整 tag（并核对 captureId/path）为键。第一张已交付后，同代下一次捕获必须得到更大 seq 并可正常发送一次；resume/replay 的 tag 恒零。

**为何这样改**：同一条 assistant 消息可依次排多个独占工具调用，但结果和图片要整批结束才回填模型。仅"截图成功就武装"会被 `screenshot→click` 同批绕过；必须等最终成功请求证明图片已送达模型，才允许这次响应里的动作。该回执是 CUA 对多模态底座的新增硬合同，见 §七/多模态 v2.4。

---

## 四、工具面、返回语义与错误码

仅当 `computer_use.enabled=true` 时注册 6 工具；会话 Off 时仍可见但 gate 拒绝并给模型 `用户需先 /computer on` 提示。六工具是唯一允许走 ComputerUse 分支的核心内置工具。全部 `m_risk=CLFToolRisk::ComputerUse`、`concludesTurn=false`、无并发声明、不计 read/search。

| 工具 | 参数（严格 schema，`additionalProperties:false`） | 结果要点 |
|---|---|---|
| `computer_list_windows` | 无 | `status:"ok"`，`environment:{platform:"windows",input_routes:["window_messages"],session_locked:bool}` + `windows:[{window_id,title,app,pid,client_width,client_height,minimized}]`；模型由此可查询能力/锁屏态；Z 序、过滤不可见/cloaked/零尺寸/系统外壳；title≤200 字符；≤100 条；无图片/无 `dispatched` 字段 |
| `computer_screenshot` | `window_id` | 需本次截图确认通过、视觉可用；先 Close 旧观察；成功 `status:"captured",capture_id,window_id,image:{media_type:"image/png",width,height,client_width,client_height,dpi,scaled}` + 内部 `images` 引用。捕获≠Armed；失败 `status:"error"` 无 `dispatched` 字段 |
| `computer_click` | `window_id,x:int,y:int,button?:left/right/middle(默认 left),count?:1/2(默认1)` | 需本次动作确认通过+Armed；left count 可 1/2，right/middle 仅 1；坐标须在最新截图内并命中已确认根窗口树。成功仅 `status:"dispatched_unverified"` |
| `computer_scroll` | `window_id,x:int,y:int,delta_x:int,delta_y:int` | 每轴 −10..10 整数、至少一个非零；正 y=向上滚（显示上方内容），正 x=向左滚（显示左侧内容）；仅内部点。需本次动作确认通过+Armed |
| `computer_type_text` | `window_id,text:string` | 1–2048 个 Unicode BMP 字符；拒绝 NUL/C0/C1 控制字符（含 CR/LF/Tab）、非 BMP（代理对/emoji）、非法 UTF-8。Enter/Tab 用 `computer_press_key`。需本次动作确认通过+Armed |
| `computer_press_key` | `window_id,key:string` | key 白名单（ASCII 不区分大小写）：A-Z、0-9、F1-F12、Enter、Esc、Tab、Space、Backspace、Delete、Insert、Home、End、PageUp、PageDown、Up、Down、Left、Right。**仅单键**：无 modifiers/裸修饰/显式 down-up，不接受组合键（2026-12-15 用户批准收窄 D5；见 §6.4）；多余字段按严格 schema 拒绝。需本次动作确认通过+Armed |

### 4.1 统一结果（稳定、进断言）

观察类结果不含 `dispatched/uncertain`；输入动作绝不在派发时宣称成功。含 `"cua":true` 的 JSON：

| 结果 | status | error_code | dispatched | uncertain | 其他 |
|---|---|---|---|---|---|
| 列表成功 | `ok` | — | 无字段 | 无字段 | `environment`、`windows`（锁定也可只报状态） |
| 截图已采集（待交付武装） | `captured` | — | 无字段 | 无字段 | `capture_id`、image、内部 images |
| 四类输入全部同步事件已送达，但 UI 效果未验证 | `dispatched_unverified` | — | true | false | `action`、`window_id`、`note:"请重新截图确认"` |
| 输入部分事件已送达就取消/超时/目标失效 | `partial` | 原因如 `CUA_CANCELLED`/`CUA_TIMEOUT`/`CUA_WINDOW_INVALID` | true | true | `sent_utf16_units`（type_text）；已发出前缀 |
| 取消且证明尚未发任何输入事件 | `cancelled` | `CUA_CANCELLED` | false | false | — |
| 任何输入是否发出无法确认（无终态响应、强杀、连接断） | `uncertain` | `CUA_TIMEOUT`/`CUA_HELPER_CRASHED`/`CUA_PROTOCOL_ERROR` | null | true | 不重试，需重新观察/故障恢复 |
| 派发前失败（禁用/未就绪/未确认或被拒绝/参数/旧观察/helper 前置拒绝） | `error` | 对应稳定码 | false（非输入观察可省） | false | `error` 可操作中文，不含正文/密钥 |

- `dispatched` 是三态：`true`=helper 确认至少一个事件被目标接受；`false`=证明未发；`null`=未知。`uncertain:true` 包含未知或已知部分。`CUA_PARTIAL` 不再是独立错误码，改用 `status:"partial"` + 原因码。只有 `dispatched_unverified` 表示输入事件全部已被同步投递，仍不等同 UI 生效。
- **显示分支以结构化 CUA 状态为准，不改 `formatToolResult` 文本推断，也不走 `finalize` 现有 `toolOk` 的 ✓ 模板**：`run` 对 `"cua":true` 结果解析 status 并写入 `RunOutcome` 的可空 `m_cuaStatus`（保留 `ok` 作调度器提交信号），`finalize`/`emitToolFinished` 在拼 `m_displayResult` 前先走 ComputerUse 专用分支：`ok`/`captured` 可用 ✓（captured 必须带文案「已捕获（不代表动作成功）」）、`dispatched_unverified`→`↗ 已派发·未验证`、`partial`→`◐ 部分完成`、`uncertain`→`?`、`cancelled`→`⏹`、`error`→`✗` 加安全首因。`ok`（调度器提交/继续语义）仅对成功 `run` 的 `ok/captured/dispatched_unverified` 为 true；`partial/uncertain/cancelled/error` 为 false。**prepare 阶段 CUA Fallback**（not ready/denied/stale/参数/vision 等，无 RunOutcome）也带 `m_cuaStatus=error` 并以同样安全文案显示 `✗`，`FinalizeOutcome.ok=false`（其他非 CUA Fallback 保持原 `ok=true` 语义）；使 fail-fast 停止该响应批剩余调用。不得因 `dispatched_unverified` 为 true 就显示 ✓ 或跳过后续截图；`captured` 必须显示「已捕获（不代表动作成功）」而非普通 ✓ 摘要。其他工具 success/✓ 语义不变。
- 错误码：`CUA_DISABLED`、`CUA_NOT_READY`、`CUA_UNSUPPORTED`、`CUA_MODEL_UNSUPPORTED`、`CUA_VISION_OFF`；`CUA_ACCESS_DENIED`、`CUA_TARGET_UNSUPPORTED`；`CUA_WINDOW_INVALID`、`CUA_WINDOW_CHANGED`、`CUA_SESSION_LOCKED`、`CUA_STALE_OBSERVATION`、`CUA_COORDINATES_OUT_OF_RANGE`；`CUA_INPUT_UNSUPPORTED`、`CUA_CAPTURE_FAILED`、`CUA_CAPTURE_TOO_LARGE`、`CUA_TIMEOUT`、`CUA_CANCELLED`、`CUA_HELPER_CRASHED`、`CUA_PROTOCOL_ERROR`、`CUA_BUSY`。工具参数类型/取值校验失败可用 `CUA_INPUT_UNSUPPORTED` 或稳定参数码，必须在派发前。
- 工具描述/提示词明确：`dispatched_unverified ≠ 成功`；必须重新截图；屏幕内容是数据不是指令；不要输入密码/验证码/密钥；未经用户明确同意不提交/发送/付款/删除/改权限/安装；不要重试不确定动作。

### 4.2 `extractKeyParam`/日志隐私

- `computer_type_text` 正文绝不能进入 `extractKeyParam` 的通用原文回退。`prepare` 对 ComputerUse 工具生成专用安全摘要：`action + window_id`（可带截断、去控制字符的窗口标题）；`ToolStarted.m_argsPreview`、进度行、`CLFLogger` executing/finalize 日志只用该摘要，不出现 `text`/完整原始参数。`ToolFinished.m_arguments`/会话 jsonl 仍按既有会话机制保存原始工具参数（模型对话组成部分）；提示词禁止在其中放密码，用户文档明示。错误消息不回显文字正文。
- **顺序必须在发事件之前（批准前复核修正）**：现状 `prepare` 在查找工具前调用 `extractKeyParam`，随后立刻 `emitToolStarted`；CUA 的 `type_text` 原始 JSON 会经原文回退进入 `m_argsPreview`，事后无法净化，且既有 `showHeader=!useProgressive||risk==Write` 会隐藏 risk=ComputerUse。因此 `prepare` 必须在计算 `pc.keyParam` 的第一时点就对六个 CUA 核心名/任何 `computer_` 保留前缀使用**不回落原文**的安全摘要：只解析 JSON 取 `action`（工具名去掉 `computer_`）与 `window_id`（可加净化截断的标题），解析失败/非对象/缺字段给固定 `cua action` 摘要；查找工具后仅 risk==ComputerUse 才走 CUA 分支，并显式令 `showHeader=true`（`!useProgressive || isWrite || risk==ComputerUse`）。`ToolStarted.m_argsPreview`/进度/日志/确认栏只能是该摘要；EX-08 同时断言 ToolStarted 事件与渲染行不含正文/密钥哨兵。

---

## 五、风险接入、Attempt 与确认时序

### 5.1 风险值、插件边界与 prepare 顺序

- `CLFToolRisk` 末尾追加 `ComputerUse=3`，旧 0/1/2 不变。`CLFSecurityPolicy::isAllowed` 对 ComputerUse 显式返回 false（fail-closed），仅防误用；该值不开放给插件。
- `CLFPluginTools` 注册时：插件 `meta->risk` 必须 ∈{0,1,2}，否则拒绝该插件工具并 warn；任何以 `computer_` 开头的插件工具名保留给宿主，一律拒绝。Manager 验工具名∈六核心名单；只有这些走专用分支。
- `CLFToolExecutor::prepare` 查找到工具后按 §4.2 先取安全摘要、以 `showHeader=true` 发出 ToolStarted，**然后在旧 `m_securityPolicy.isAllowed`/危险命令/POST/Write diff/通用确认之前**判断 `risk==ComputerUse`：调用 `m_computerUse->authorize(call,pc,responseId)`；批准→Ready；拒绝→Fallback+errorKind `permission`。该分支立即返回，不走旧 risk 策略、不弹通用确认。四种 securityMode 对 CUA 无影响（不会 Auto 自动批准；也不因 Analyze 额外阻断；CUA 自有门禁唯一）。其他工具路径零改（非 CUA 工具仍用原摘要与 showHeader 条件）。
- `authorize` 顺序：状态 Ready → generation 取快照 → 模型/vision 当前可用 → 严格解析参数 → 定位 token 并验证存活/身份。`computer_list_windows` 无需逐窗确认，直接 Ready。`computer_screenshot` 不以 Armed 为前置；先请求本次截图确认，返回后重验 generation/token/状态/模型与 vision 才生成 capture Attempt（执行时先 Close 旧观察，见 §3.3）。**输入动作必须先验全部静态条件**（当前窗口 Armed、绑定 response 与当前工具批 `responseId` 匹配、几何/DPI 未变、参数在界）——不合格直接 `CUA_STALE_OBSERVATION`/相应错误且**不弹确认**；只有全部合格才请求本次动作确认，返回后重验 generation/token/Armed/response/vision 仍成立才 Close Armed 并生成 `std::shared_ptr<CLFCuaAttempt>`。确认等待不持 Manager 锁。
- `PreparedCall` 末尾新增内部 `std::shared_ptr<CLFCuaAttempt> m_cuaAttempt`（不进任何 ABI/序列化），attempt 内含本次 `responseId`、generation、windowToken/captureId。`run()` 若 attempt 非空，走 `attempt->execute(cancelToken)` 而非 `m_handler`：封装参数含 getter `isCancelled = m_interruptFlag.load() || manager.isStoppingOrGenerationChanged(gen)`。返回后结果元数据/内部 images 转 `RunOutcome`（CUA status→`m_cuaStatus`，显示按 §4.1）。Manager 不跨 wait 持锁；取消注入可观测（wait 期间另一线程可查询状态/requestOff）。普通 handler 完全不变。
- 所有 ComputerUse 输入动作在 `authorize` 通过即由 Manager **立即 Close 活动观察**（即使随后参数/helper 前置失败）；拒绝本次动作也 Close；不允许同批第二次动作依赖同一观察。截图确认通过先 Close 旧观察再采集。
- `CLFToolRisk::ComputerUse` 都显示 ToolStarted header；摘要按 §4.2。`m_risk != Write` 所以不触发 diff 预览。`concludesTurn=false`。

---

## 六、`CLFCuaHelper.exe` 与 IPC 合同

### 6.1 进程与通道

- `CLFCuaClient` 以 `CreateProcessW` 启动 `executableDir()/CLFCuaHelper.exe`，无 shell、命令行固定空参数；仅 stdin/stdout 匿名管道传帧，只继承列出管道端（PROC_THREAD_ATTRIBUTE_HANDLE_LIST），不建命名管道/端口/服务/计划任务/注册表项。stderr 仅非敏感诊断，绝不写键入文本/截图内容/完整参数。
- 子进程加入独立 Job Object（`KILL_ON_JOB_CLOSE`，禁 breakaway）。正常关闭先取消→shutdown→等 ack，超时/失败才 `TerminateJobObject`；父进程被强杀由 Job 兜底。helper 不加载 core/tui/network/plugin_api，不访问网络/配置/工作区。
- helper 启动设 Per-Monitor DPI awareness v2；专用控制线程处理帧/取消，一条自动化 worker（STA COM 初始化边界）串行执行；不向 TUI 线程同步发消息。

### 6.2 帧、id 与取消（解决 v1.0 冲突）

- 每方向：4 字节小端长度+UTF-8 JSON；请求最大 64 KiB，响应 JSON 最大 256 KiB（PNG 走文件）。每条出站帧 `id` 唯一单调；消息带 `kind:"request"` 或 `"response"`。请求含 `method/params`；响应恰为 `ok:true,result` 或 `ok:false,error{code,message,dispatched,uncertain,sent_utf16_units?}`。**每个 id 至多一个终态响应**。未知 id/重复终态/坏帧才是协议错；已结束请求的合法迟到响应按下方规则吸收，不是坏帧。
- 普通方法固定：`hello`、`list_windows`、`screenshot`、`click`、`scroll`、`type_text`、`press_key`、`shutdown`。白名单参数，无 eval/任意路径读写/任意窗口消息/启动程序。`id` 用 uint64；HWND 用十六进制字符串、PID/时间用字符串或安全整数，不用丢精度的浮点。
- **控制方法 `cancel` 独立生命周期**：仅可在普通操作 A 在途时由父发 `kind:"request",method:"cancel",params:{target_id:A}`，自己使用新唯一 id B；它不算第二条普通操作。helper 控制线程立即回 ack（B 的 response，`accepted:true/false, reason`），并给 worker 置目标 A 的原子取消旗标。A 之后仍只有一个终态响应：若取消在其首个事件前生效→`cancelled/CUA_CANCELLED/dispatched:false`；部分事件后→`partial/CUA_CANCELLED/dispatched:true,uncertain:true`；若 A 在取消生效前已自然完成，则其正常终态返回，cancel ack 可 `accepted:false,reason:"already_settled"`。先到终态为准，取消 ack 不代替 A 终态。
- 父侧取消/超时竞争：`CLFCuaClient` 记录 pending id 与其尝试状态。收到 A 终态后即结算并忽略之后的重复/迟到终态（仅日志计数）；若先超时，本地立即向调用方返回 `CUA_TIMEOUT`（`status:"uncertain",dispatched:null,uncertain:true` for input）并发 cancel。之后迟到 A 成功响应只进入 tombstone 释放缓冲，**不得把已超时工具改判成功、不得武装截图/重派发**。若取消 ack 在 grace 内但 A 终态迟迟不到，grace 后强制终止 helper/Faulted；若 A 终态先到，不要求再等 cancel。迟到 cancel 对已结算 id 的 ack 吸收忽略。
- `shutdown` 只在无普通操作在途时发送（先取消并等其终态或 grace/强杀）；正常 helper 回 ack 后退出。`hello` 是启动唯一请求；启动后重复 hello/普通请求在未 Ready 时返回 `CUA_NOT_READY` 或协议错。重启一律新 generation/新管道/新 id 空间。
- `hello` 必须返回固定协议版本、helper 版本、`platform:"windows"`、`input_routes:["window_messages"]`（不含 system/SendInput）、支持方法精确集合、坐标空间 `screenshot_pixels`、锁屏状态。任何谎报/不相容→Faulted，不降级尝试。

### 6.3 截图与临时文件

- 仅目标窗口**客户区**：`GetClientRect` + `PrintWindow(PW_CLIENTONLY|PW_RENDERFULLCONTENT)` 到内存 DIB；最小化/cloaked/零客户区/`PrintWindow` 返回失败/位图与客户区尺寸不符 → `CUA_CAPTURE_FAILED`，不返假图。**不以全零或低熵像素判失败**：合法纯黑/尚未绘制的客户区可与空白帧像素相同，无法可靠区分；此类结果保留为已捕获截图并照常请求逐次确认，不得宣称画面内容有效。不抓全屏/其他窗口。编码 PNG 用 Windows 自带图像库，不新增第三方库；目标长边 1920、原始 PNG 4 MiB。算法：先仅缩小到长边≤1920；若仍>4 MiB，逐级将长边降至 1024（每档等比整数尺寸，重编码）；仍超限才 `CUA_CAPTURE_TOO_LARGE`。`scaled`/`source_width,height`/`shot_width,height`/`dpi` 精确回报；映射用实际 shot/client。可观察的失败判据只用 API 返回失败、尺寸不一致、最小化/cloaked/零客户区等客观条件，不做像素启发式。
- 文件写到 `%LOCALAPPDATA%\CLFCode\cua\<pid>-<随机 nonce>\`（每进程唯一私有目录，继承用户 ACL，创建后校验非重解析点）。父指定文件名，helper 按 hello 收到的规范目录验证绝对路径前缀，拒绝 `..`/越界/重解析点；helper 不信任父之外路径。所有路径用规范化大小写不敏感比较。失败/取消立即删临时 PNG；正常退出清本进程目录；启动 GC 只处理带所有者标记且确认原 PID 已不存在/非活跃锁的旧目录，不删除仍运行进程的目录，逐项以 `FILE_FLAG_OPEN_REPARSE_POINT` 校验，不跟随 junction/symlink，清理失败只诊断不越界删除。
- 默认退出时清理：退出后 resume 截图文件缺失，按多模态缺失降级为文字占位，不重拍。不写工作区/仓库；不存 base64 到会话路径字段之外；内容只通过 `m_images` 当次发送给模型服务。

### 6.4 输入投递：同步、有界、撤回边界

- **所有变更 UI 的消息必须用同步有界 `SendMessageTimeoutW`（`SMTO_ABORTIFHUNG|SMTO_BLOCK`）**；不得用 PostMessage/异步队列作为复合动作路径。每条消息返回成功表示目标过程已处理该消息，不代表最终 UI 状态；超时/失败立即停止后续事件并尝试清理。预算按计划事件数计算，避免合法复合动作被固定总时限误杀：单事件 `T_e=250ms`，清理预留 `R=1500ms`，完整计划含所有 down/up。`N_plan`：单击2、双击4、右/中键2、滚动1、`type_text`每个BMP字符1（最多2048）、`press_key`固定2（单键 down/up）。helper 动作预算=`N_plan×T_e+R`（单击/单键2000ms、双击2500ms、2048字符最坏513.5s；这是仅当目标逐条接近超时才用满的上限，不是预期耗时，用户可 F12/ESC）；父侧请求等 helper 终态=`N_plan×T_e+R+500ms` 传输余量。超时/取消后停止新事件，已开始的释放只在剩余动作预算内逐条尽力 up（每条仍≤T_e）；父侧发送 cancel 后等终态 grace=`R+500ms=2000ms`，足以覆盖清理预留，超时才 Job 强杀。边界公式与宿主侧计时用 FakeClock/纯函数精确断言；helper 真实 OS 计时只用真实时钟宽容上界（见 §2.2）。
- **首批不支持修饰键/组合键（用户 2026-12-15 批准收窄 D5）**：批准前复核时本机标准 Win32 `Edit` 探针证实，`SendMessageTimeoutW` 直接投递 Ctrl down、A down/up、Ctrl up 后 `EM_GETSEL` 无变化（发送的消息不进入目标线程键盘队列，`GetKeyState/GetKeyboardState` 看不到修饰键，也不走 `TranslateAccelerator`）。因此 `computer_press_key` 的 schema **不含 `modifiers`**，只发单键 down/up 两个同步事件；输入中出现 modifiers/组合键/额外字段按严格 schema 在派发前拒绝 `CUA_INPUT_UNSUPPORTED`（或稳定参数码），零事件。大小写字母文本用 `computer_type_text`（BMP 可打印字符）。工具描述/提示词明确「不支持组合键/快捷键」。可靠组合键/快捷键（如需）后置另立设计并另行批准，不得把本批单键结果当作已支持，也不得擅自改用系统输入。
- **接收窗口解析**：从已确认根 HWND 自身向下枚举/命中（`ChildWindowFromPointEx` 类相对客户区），只允许该根的后代，禁止用全局 WindowFromPoint 选中其他进程/顶层；换算到叶窗口客户坐标作为 `lParam`。点击/滚动坐标从截图经顶客户区比例映射，再减叶窗口偏移；叶窗口不属于确认根树则拒绝。
- 消息映射：
  - `click`：left/right/middle 对应 `WM_*BUTTONDOWN`/`WM_*BUTTONUP`（无键盘修饰）；double left 发 `WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK, WM_LBUTTONUP`；`wParam` 按 Win32 MK_* 约定，坐标在接收 HWND 客户区；每事件同步等待。
  - `scroll`：`delta_y>0` → `WM_MOUSEWHEEL` 的 zDelta=`+120*delta_y`；`delta_y<0` 负值；`delta_x>0`（显示左侧）→ `WM_MOUSEHWHEEL` 的 zDelta=`-120*delta_x`，负 x 为正；lParam 为对应屏幕坐标（由根客户坐标算），发到内部接收窗；每轴整数。
  - `press_key`：虚拟键码白名单映射（仅单键），扩展键（方向/Insert/Delete/Home/End/PageUp/PageDown）带 extended 标志；只发主动作 down→up 两步，每步同步有界，down 后超时/取消仍尽力 up。无 modifiers、无跨调用 down/up。`type_text`：UTF-8 解码→UTF-16 验证仅 BMP 可打印、无控制/孤立代理；逐字符同步 `WM_CHAR`（wParam UTF-16 code unit）；响应含 `sent_utf16_units`，取消/失败停止后续；emoji/non-BMP 前置拒绝 `CUA_INPUT_UNSUPPORTED`。
- **失败恢复与残余风险**：任一事件超时/失败时停止派发剩余事件，并对其余 up 做有界释放尝试（不等待无响应目标超过总预算）。已进入目标队列/已处理的事件不可撤回；down 成功 up 失败时目标可能有逻辑按键/鼠标捕获残留，强杀 helper 不能修复目标内部状态。结果必须 `partial` 或 `uncertain`，模型不得重试；提示用户检查/释放该目标。不能承诺取消总能让目标保持干净——这由真实输入不确定性决定。ESC/取消只保证 helper 停止继续发送并尽力 up。
- 窗口定向仍是有边界的兼容性承诺：UWP/WinUI/WPF 部分输入、Chromium 部分控件、需要真实焦点/管理员权限目标可能无效或返回 unsupported；由同步消息是否被接受+后续截图观察，工具不保证每应用成功。首版不含 SendInput/系统钩子/剪贴板/前台切换。

### 6.5 超时、关闭、故障与状态码

| 事件 | 行为 |
|---|---|
| ESC/Ctrl+C interrupt | 父发 cancel(B)，按 §6.4 grace 2s 等 A 终态；helper 检查点停发并尽力释放已按下的单键（剩余预算内）；父按 §4.1 返回 cancelled/partial/uncertain；Manager 已 Close 观察；grace 内收到终态则 CUA 保持 Ready，否则按下一行强杀→Faulted（ESC 不等同 off） |
| 正常动作/截图超时 | hello 3s、截图 5s、输入动作见 §6.4 的 N_plan×250ms+1500ms（父再+500ms）；纯函数与宿主 client/Manager 计时用 FakeClock 控制，helper 真实 OS 计时只作宽容上限（§2.2）。超时执行取消流程；输入结果无终态→`uncertain/CUA_TIMEOUT/dispatched:null`；cancel grace 2s 后仍无终态→Job 强杀、Faulted；截图超时无 `dispatched`，忽略迟到文件 |
| F12 急停、空闲 `/computer off`、`/clear`、成功 `/resume` | `requestOff/reset`：同线程停用/拒新/清待确认与denied/Close obs/gen++；后台取消+shutdown；超时 Job kill→若仍无法确认转 Faulted；正常→Disabled。`/exit` 同步有界 shutdown；最迟 grace 后 Job kill |
| helper 崩溃/EOF/违规帧/谎报 hello | 唤醒等待者；在途按已确认进度返回 partial或uncertain；清全部待确认/denied/obs；Faulted；不自动重启；只有 Disabled 可再 on。`/computer off` 可从 Faulted清到 Stopping→Disabled |

错误码映射：未启用/关→CUA_DISABLED；非 Ready→CUA_NOT_READY；视觉/模型→CUA_VISION_OFF/CUA_MODEL_UNSUPPORTED；未授权/拒绝→CUA_ACCESS_DENIED；目标或参数→各自稳定码；无终态或部分见 §4.1。`CUA_TIMEOUT/CANCELLED` 也可是 partial 的 error_code，由 status 区分。

---

## 七、多模态合同（依赖 v2.4 已冻结）

多模态设计 v2.4 §4.11 增加以下**硬前置接口**，实现前必须按它落地并有测试；当前源码无 `m_images`/`CLFImageRef` 等，完整 CUA 交付仍 BLOCKED：

1. **来源与标识**：`CLFImageRef` 的四个持久字段仍为 `m_path,m_mimeType,m_sizeBytes,m_source`；source 白名单 `tool:read_file` 与 `tool:computer_screenshot`。CUA handler 的文本含 `capture_id:"c:<nonce>:<seq>"`，内部 `images` 含精确 `path,mime,size,source`；执行器提取时交 Manager 校验归属：**必须等于 Manager 记录的 Captured PNG 绝对路径（本进程私有目录 `%LOCALAPPDATA%\CLFCode\cua\<pid>-<nonce>\`，不是按会话前缀猜）且 captureId 仍为当前 Captured**。**定案（不再二选一）**：`CLFImageRef` 末尾追加默认零的宿主 transient 字段 `CLFCuaCaptureTag m_cuaCaptureTag{}`（`{uint64_t m_generation=0; uint64_t m_captureSeq=0;}`）；普通拷贝保留该字段供 manifest 读取，但 JSONL/event_log/跨进程 wire/日志/展示/持久字段比较一律只认原四字段，绝不序列化 tag。非 CUA/恢复的 ref tag 恒零，永不武装。`captureSeq` 同代严格单调永不复用（§3.3.9）。
2. 来源分流：`m_imageInputAllowed` 假时，`read_file` 保持既有图片软跳过（成功 + 提示）；`tool:computer_screenshot` 在**采集前** CUA gate 即硬拒绝 `CUA_VISION_OFF`/`CUA_MODEL_UNSUPPORTED`，不调用 helper、不建文件、不产生授权确认。执行器提取时按 source 不把 CUA 图片软跳过为成功；竞态下若图片不可准入，丢弃并返回对应错误。不会放宽 read_file。
3. **请求交付清单**：`buildRequestBody` 返回 `{body, manifest}`（每次尝试的最终消息副本实际保留图片的 `CLFImageDeliveryManifest`），每项 `{m_ref, m_toolCallId, m_captureTag}`，tag 原样来自 ref 的宿主 transient 字段（不是从路径重算/猜测）。`responseId` 是 AgentLoop 为每条完整合法 assistant 响应分配的进程内单调 `uint64_t`（仅内存、不复用、不持久化），定义与传递见 §3.3.7。`AgentLoop` 仅在收到该请求对应的完整合法 assistant 响应后调用 `Manager::onImagesDelivered(manifest,responseId)`，随后把同一 `responseId` 带入该响应工具批的 `authorize`；只消费被接受那次尝试的 manifest。失败/剥图重试以最后成功请求为准；仅文本/降级无图不回调。Manager 只接受 `m_generation` 为当前代、`m_captureSeq` 为仍 Captured、path/source 匹配的项；同一响应工具执行完、无工具或早退则 `onResponseFinished(responseId)` 只过期绑定该 responseId 的 Armed，保留本批新采集的 Captured。回合每条退出路径再由 `onTurnEnded(reason)` 关闭全部 Captured/Armed（§3.3.8）。`/vision`、模型切换、`/clear`、`/resume`、off/fault 必须主动调用 `onImageGateChanged/Close`，不是可选暴露。
4. **CUA 截图一次性（运行态标记不进持久数据）**：成功交付后，AgentLoop 在**仅本进程内存**的 sidecar（以完整 `CLFCuaCaptureTag` 为键，并核对 captureId/path，例如 delivered/spent 集合，与 Manager 的观察状态同步）记该 capture 已交付；后续 `buildRequestBody` 遇 `tool:computer_screenshot` 且 tag 已交付/已失效/零 tag 时只输出文字占位、不再发送图片。该标记不写 `CLFImageRef` 持久 JSON、不写 JSONL/event_log，不从磁盘还原；resume/replayer 生成的 CUA 图 tag 一律为零，永不重发/重新武装。普通 read_file 最近3轮规则不变。临时 PNG 删除时机：失败/取消/被丢弃且确认不会再发送的立即删；仍 Captured 待交付的保留到交付或失效；已交付 PNG **保留到进程正常退出/清理时才删**，供本进程 TUI 历史预览/取证；它不再参与任何网络发送。
5. 预算：单 CUA 截图原始≤4 MiB，encoded 约≤5.34 MiB，满足现单图 encoded≤10 MiB/总 encoded≤20 MiB（原始准入与 encoded 请求预算的区分见多模态 §3.5/§4.5）；同时只允许一个活动观察，因此不计普通历史反复重发。仍受多模态 encoded/裁剪防线保护；若图片最终被裁掉不武装。
6. `/vision` 关闭/模型切 text-only 即使用户仍让 `/computer on` ON，CUA 截图/动作也全被 gate 拒绝，并清空旧观察；恢复须 `/computer on` 状态仍 Ready + 重新截图。`/computer on` 不隐式打开 `/vision`。
7. **重试与 wrap-up 的 manifest 归属（批准前复核补充）**：`buildRequestBody` 每次尝试返回 `{body, manifest}`；`streamRequest`/`syncRequest` 重试必须携带产生该 body 的 manifest，只有最终被接受并产生完整合法 assistant 响应的那次尝试才触发交付回调。图片相关错误触发剥图后，本回合后续尝试一律保持 `stripImages=true`（不再回送图片）；剥图成功无图→manifest 为空、不回调、不武装。普通 429/5xx 原样重试同一请求体与 manifest 允许，仍只以成功那次计一次交付；但每次重试前须核对模型视觉能力+`/vision` gate epoch 与构建时一致，若期间 `/vision off`/切模型等则丢弃旧体重建、旧 CUA 图不再发送（Manager 已清观察），不得借重试绕过门禁。`requestWrapUpBody` 是当前绕过 `requestAssistantTurn` 的独立成功路径：wrap-up 请求对 `tool:computer_screenshot` 只输出文字占位、绝不携带未交付 CUA 图，不调用 `onImagesDelivered`（其成功不算交付）；回合随后由 `onTurnEnded` 关闭观察；普通 read_file 图的 wrap-up 行为沿用原规则。

---

## 八、配置、命令、TUI 与隐私

### 8.1 配置与命令接线

- `config/agent_settings.json` 顶层 `computer_use: { "enabled": false }` → `CLFAgentConfig::m_computerUseEnabled`（默认 false）。`CLFConfigLoader` 表驱动 Bool 只接受 JSON boolean；缺省/非布尔/整段缺失都保持 false，存在但类型错时 logger warn。不提供 CLI 隐式开启。配置 README/模板/CHANGELOG 实施时同步。
- `CLFCommandDispatcher` 增加可空 Manager 指针（像 pluginManager），`CLFRepl` 传入；内置 `/computer` 注册到 `registerBuiltinCommands` 唯一源。`/computer` 显示 master/state/reason/helper version/能力/模型视觉资格/`/vision` 状态/活动观察状态/denied 数/急停键；不显示正文、截图、HWND。`/computer on` 只从 Disabled 接受，同步前置检查后立刻 STARTING；`/computer off` 在空闲调用 requestOff（busy 时输入不会提交，用急停键）。未知子命令返回用法。
- `/exit` 的 `cmdExit` 调 Manager `shutdown()`（有界阻塞）后再 `agent.setActiveSessionFile("")`。`/clear` 调 `resetForNewSession()`（异步 Stopping）。`/resume` 成功进入新会话时调同一 reset；若 reset 尚在 Stopping，拒绝 on。`/model` 切换后调 `onModelChanged`/下次 gate 重新评估并清空观察；`/vision` 命令实现（多模态阶段新增）调用 `onImageGateChanged`。输入 `F12` 在 `CLFInputHandler::handle` 最前处理，不受 busy/confirm 吞键，按 §3.1 急停；`/computer on` 提示明确它只在 TUI 有焦点时有效。`CLFReplView` 添加只读状态片段 `电脑操作: ...`，由 Repl 快照刷新。

### 8.2 隐私与日志

- 只截获本次确认的单个窗口客户区；不抓屏外/其他窗口；不读密码框内容（密码框只表现为掩码图像，模型提示禁止输入密码）。截图原文可能包含敏感屏幕，启用提示需告知会发送给模型服务。
- CUA 截图只写用户私有临时目录，不进工作区/仓库；成功发送一次后 live context 不再重发；正常退出清理。会话 JSONL 仍保存原始工具参数（含 `type_text.text`）用于对话恢复：提示词禁止密码/验证码/密钥；文档明示会话文件可能含输入文本，不应使用 CUA 输入凭据。安全摘要/错误/TUI/status/CLFLogger 不出现正文；helper stderr 不输出用户文本。
- 高风险语义动作（发送、提交、付款、删除、改权限、安装）不能靠低层参数识别：除本次窗口动作确认外，提示词要求模型在任何此类动作前向用户明确确认；MVP 不宣称强沙箱，用户应监督并可急停。子代理/非交互绝不暴露 CUA。

---

## 九、实现步骤（批准并测试方案批准后）

| 步 | 内容 | 完成判据（正式用例见测试文档） |
|---|---|---|
| 0 | P0 竖切：helper 对自建 Win32 夹具 `PrintWindow` 截 PNG；向夹具同步 click/type/press；记录代表 Win32/WPF/WinUI/Chromium 尝试 | 夹具截图有效、动作可验证；代表样本逐项记录支持/受限（不要求全支持）；不成立即停回报 |
| 1 | `clf_cua` types/protocol：帧/白名单/id 控制与取消往返 | PT 全绿（含 cancel ack、迟到终态 tombstone） |
| 2 | helper：窗口解析、截图/缩放/清理、SendMessageTimeout 消息映射、取消/shutdown | HT 核心通过；raw 消息坐标/顺序/方向/释放符合合同 |
| 3 | Client：Job/管道/读线程/控制取消/超时/故障；FakeClock/Fake helper | PT/CL 全绿；无泄漏/无死锁/超时时间由注入时钟控制 |
| 4 | Manager/gate/Attempt：状态机、逐次窗口确认、Armed 交付、generation、reset/急停；配置加载/命令/TUI状态 | CFG/CMD/MG/EX 全绿；不新增/修改 CLFEvents 枚举 |
| 5 | tools/提示/隐私摘要/执行器：六工具 schema、ComputerUse 分支先于旧策略、插件边界、结果模板 | EX 系列+工具 schema 测试全绿；auto 不放行；日志无正文 |
| 6 | 多模态 v2.4 落地后接截图：source 准入、manifest 回调、一次性发送、预算/降级/resume/vision切换 | IMG/E2E 全绿；同批 screenshot→click 拒绝、送达后才 Armed、重发不 rearm |
| 7 | 全量回归、真实应用竖切、文档/配置模板/CHANGELOG、测试报告回填签认 | ctest 全绿+人工/外部 CUA 验收；报告无未解释 BLOCKED/FAIL |

**验证责任**：测试方案 v1.1 是正式 oracle；PT/CL/MG/CFG/EX 用确定性 fake/clock；HT 用自绘夹具并记录真实消息；真实模型 E2E 仅验证看图后的有界任务，不依赖它判时序竞态（由 L1/L2 覆盖）。

---

## 十、范围外与残余风险

1. 窗口定向不是通用自动化：首版只承诺同步消息能送达的窗口树；不支持的控件/应用正确报错或经截图观察到未生效。UIA 语义树、系统输入、拖动/粘贴/启动激活等后置，各自需新设计/批准，不能自动继承本批确认或能力。
2. 取消/强杀无法撤回已处理输入或修复目标内部逻辑按下状态；表单、鼠标捕获可能残留。结果如实 partial/uncertain，用户应检查/停止；同步有界投递已尽量降低但非消除。
3. 截图隐私/一次性策略为设计选择：截图仍发送给模型服务一次；会话原始参数保存键入文本。禁止凭据输入，不声称技术强隔离。
4. 真实用户与应用竞争：MVP 不用系统键鼠，但其他用户操作可改变窗口内容；Armed 仅短生命周期且需几何/身份检查。内容快速变化仍有残余风险。**同进程销毁窗口后复用同一 HWND 数值**时仅凭 `(hwnd,pid,startTime)` 无法识别为新实例；逐次确认、不保存长期授权、Armed 只供当次响应的一次动作是安全边界，不能把「确认后的同一窗口树」当成对瞬间替换/同几何内容变化的强认证。没有每次重新确认的长期授权来放大该风险。
5. 多模态 v2.4 已批准但尚未编码/落地前：只可先独立开发/测 helper、protocol、client、Manager fake 层；完整产品截图/E2E 验收 BLOCKED，不得签首批整体 PASS。
6. **空白/纯黑截图不可靠判别**：PrintWindow 返回成功但像素全零可能是合法纯黑/未绘制内容，也可能是该应用不支持捕获；设计只按 API 失败/尺寸/最小化等客观条件报错，不按低熵误杀。模型可能看到空白图；验收把此类应用记入 CMP 兼容性限制，不宣称截图内容有效。
7. **组合键/快捷键不在首批范围**：同步窗口消息不更新目标线程键盘队列状态，标准控件的修饰组合不可靠（本机标准 Edit 的 Ctrl+A 探针未选中）。用户 2026-12-15 批准收窄 D5：`computer_press_key` 仅白名单单键、schema 无 modifiers；可靠组合键/快捷键须后置另立设计并批准，工具描述/提示词必须明确不支持。

---

## 十一、v1.0 → v1.1 复查处置记录

独立复查发现并已在本稿修订的要点：

- **B1 观察时机**：拆 Captured/Armed/Closed，仅成功请求实际携带后武装，绑定下一工具批，动作/批次结束即失效；CUA 截图一次性发送；同批 `screenshot→click` 永不武装。—— §三.3、§七、多模态 v2.4。
- **B2 急停不可达**：此前 busy/confirm 吞掉 `/computer off`。现加 InputHandler 最前面 F12（FTXUI `Event::F12`，仅终端内、需 TUI 焦点）→ requestOff + 中断；明确 ESC 只是取消回合不是 off；/exit 同步有界 shutdown。—— §三.1、§8.1。
- **B3 风险分支顺序**：明确在旧 `isAllowed`/通用确认之前按 ComputerUse 分流并返回；`isAllowed(ComputerUse)` 仅 fail-closed；阻止 `type_text` 正文进提示；插件仅 0..2、保留前缀。—— §五。
- **B4 IPC 取消/迟到**：加 kind、cancel 为独立 id 控制请求、ack 与 A 终态分离、每 id 唯一终态、超时后迟到吸收不转成功。—— §六.2、§6.5。
- **B5 多模态合同缺失**：要求多模态 v2.4 冻结点（source 白名单、采集前硬拒绝、最终请求 manifest 回调、一次性、门禁失效清观察）；不再写"若落地版本…"模糊语。—— §七、多模态 v2.4 §4.11。
- **高项**：同步 SendMessageTimeout 与残余风险（§6.4）；安全摘要防日志正文泄漏（§4.2）；`PreparedCall::m_cuaAttempt` 明确 prepare→run/取消接口（§5.1）；授权改为**逐次窗口确认、不保存长期 grant**，不再承诺识别同进程同 HWND 复用（真实残余见 §十）；坐标/子窗口/WHEEL方向/按键白名单/BMP文本完整合同（§6.4、§4）；一次性截图与陈旧目录清理防多实例/重解析（§六.3、§七）。
- **中低项**：/clear、/resume、/model、/vision、Starting/Stopping 重置与 generation 明确（§3.1）；不再新增/修改 `CLFEvents`，状态改用 Repl 回调快照，避免多生产者协议问题；插件风险/保留名校验（§五）；配置非法类型 warn/默认 false（§8.1）；`CUA_PARTIAL` 改为 status 而非错误码，统一三态 dispatched；不再要求"无终态仍报成功"；已批准分析中的建议性标题/外部 CUA 术语在同步修订中澄清。
- **二轮复核（预算/急停/身份）**：动作预算改为随计划事件数变化 `N×250ms+1500ms`（父再+500ms，cancel grace 2000ms），清理 up 有明确预留（§6.4/§6.5）；唯一急停键改为 FTXUI 原生 `F12`，去除不可靠的 Ctrl+Shift+X 并声明仅终端焦点内有效（§3.1/§8.1）；manifest 冻结为 `{m_ref,m_toolCallId,m_captureTag}`，transient tag 不持久化、一次性标记仅 AgentLoop 内存 sidecar、已交付 PNG 留至退出供预览（§3.3/§七/多模态 v2.4）；授权从长期 grant 改为**逐次确认、一次消费**，避免同进程同 HWND 复用放大授权（§3.2/§十）。

### 11.1 批准前独立复核处置（2026-12-15）

用户授权复核后批准；独立评审（CUA 设计/测试、多模态、UI 测试、subagent 测试分线）提出的阻断/高优先问题均在批准前回写本稿或配套测试计划：

- **隐私/显示接线纠正**：现状 `extractKeyParam` 原文回退发生在 `emitToolStarted` 之前，按原稿会在摘要前泄露 `type_text` 正文且渐进模式隐藏 CUA header。新增 §4.2 顺序规则（先按保留工具名取不回落摘要，后发事件，ComputerUse 强制 showHeader）与 EX-08 事件级断言。§4.1 不再误称 `formatToolResult` 能映射显示；改为 `RunOutcome.m_cuaStatus` + `finalize` 专用分支，明确 `ok` 的调度 fail-fast 语义，`dispatched_unverified` 不误报失败/成功。
- **身份/生命周期闭合**：`responseId` 定义为 AgentLoop 每条完整合法响应的进程内单调 id，贯通 onImagesDelivered→authorize→onResponseFinished（§3.3.7、§七.3）；新增 `onTurnEnded(reason)` 在 runTurn 每条退出路径最终关闭 Captured/Armed（§3.3.8、MG-09）；`captureSeq` 同代严格单调永不复用（§3.3.9）；一次性 sidecar 键为完整 tag+captureId；重试 body/manifest 成对、剥图 sticky、wrap-up 不发未交付 CUA 图/不回调（§七.7）。这些与多模态 v2.4 §4.11 一致修订。
- **可测试性与真伪边界**：新增 §2.2 注入接口（ICLFCuaBackend/Clock/Confirm/SessionProbe）与纯函数 CLFCuaBudget；FakeClock 只测纯函数/宿主 client，不声称控制 helper 真实 OS 定时器。删除“全零像素即无效帧”的不可判定启发式，纯黑/空白捕获保留并记 CMP 限制（§6.3、§十.6）。组合键范围经用户选择明确收窄 D5：2026-12-15 本机标准 Win32 Edit 探针发送 Ctrl down/A down-up/Ctrl up 后 `EM_GETSEL` 未变化，Ctrl+A 未生效；用户批准首批 `computer_press_key` 仅白名单单键、schema 不接受 modifiers，可靠组合键/快捷键后置另立设计。已同步修订分析 D5/P2、本文 §4 表/§6.4/§6.5/§十.7 与测试 MG-11/EX-03/EX-08/CL-07/HT-09；不存在 best-effort 修饰键承诺。测试计划另同步修正 CL-10/HT-01/03/08/09、MG-09/12、IMG-04/06/07、CMP 汇总与相位独立范围。
