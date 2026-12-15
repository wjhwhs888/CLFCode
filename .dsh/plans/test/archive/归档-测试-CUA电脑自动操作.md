状态：已批准

# 测试-CUA 电脑自动操作（方案与报告模板）

- **状态**：**已批准 v1.1（2026-12-15，经批准前复核修订）**；与设计 v1.1、多模态 v2.4 同于 2026-12-15 批准（用户授权复核后）。**执行状态（2026-12-15）：产品 CUA 已实现并完成自动化、真实 API/视觉模型/真实窗口 LIVE 与真实 FTXUI 人工确认条/F12 smoke，用户签收 PASS，随 v0.11.0 发布。** 正式证据入口：`.dsh/CUA-C-low-验证报告.md`、`.dsh/CUA-C-high-进度报告.md`、`.dsh/CUA-LIVE-验证报告.md`、`.dsh/plans/test/screen/图*.png`（人工16张）。本文件保留为已批准方案模板；原93项编号未逐项回填、不能据此逐项声称独立PASS，签收以汇总报告为准。
- **被测设计**：`.dsh/plans/design/设计-CUA电脑自动操作.md`（v1.1 已批准）。
- **上游依据**：`.dsh/plans/analysis/分析-CUA电脑自动操作.md`（已批准，D1-D8 锁定；D5 经用户 2026-12-15 批准收窄，首批无 modifiers/组合键）；产品 CUA 的图片依赖由 `设计-多模态图片输入.md` v2.4（已批准）§4.11 冻结。
- **执行说明**：功能已实现并发布，实际执行记录/结果以三份正式汇总报告和人工截图为证据；本模板 §§12/13 的逐项编号表未回填，不代表每个编号都已单独执行或单独判定。
- **对象区分**：产品 CUA = 本仓库待实现的 `computer_*`；外部已启用 CUA = 可选验收助手，只用于驱动 TUI/截图取证，不是被测功能或其依赖。

---

## 一、目的、判定与证据

验证首批 CUA：**未经真实送达的观察不能驱动动作；每次截图/每动作都要单独窗口确认且只消费一次；失败、取消、急停和依赖缺失都能收敛到真实状态，不虚报成功。**

- 证据：确定性 ctest/状态机断言/Fake helper/自绘夹具原始消息与状态为主；截图只作界面可见/人工确认，`dispatched_unverified` 不等于生效。
- **PASS**：该用例全部断言满足且有可追溯证据；**FAIL**：明确违反；**INCONCLUSIVE**：未形成场景、错过状态或证据不足；**SKIP**：场景不适用且写明原因；**BLOCKED**：依赖/环境未就绪暂不能执行；**FLAKY**：同一用例结果不一致，必须定位根因。INCONCLUSIVE/SKIP/BLOCKED 都不算 PASS，重跑不能掩盖 FLAKY。
- 禁测：真实用户密码/验证码、支付/私密内容、真实数据删除、提权/UAC 输入、锁真实桌面。自动化只用专用夹具、合成文本/专用配置/会话；真实 API 仅在确定性层全绿、额度获准后少量执行，不把密钥写入证据。
- 证据包：用例 ID、提交/版本、日期、OS/DPI、模型/`computer_use.enabled`/`/vision`/会话状态、执行方式、脱敏截图路径、ctest 输出/结果 JSON/会话摘要/进程与计时。预期结果在本文件固定；结果只在 §12/§13 回填。

---

## 二、分层、依赖门禁与术语

| 层 | 套件 | 是否需要真实桌面/真实视觉 API | 主要职责 |
|---|---|---|---|
| L1 无桌面确定性 | CFG、CMD、PT、CL、MG、EX、SEC | 否（FakeClock/FakeBackend/Fake helper/脚本化模型驱动） | 配置、命令/急停、协议、client、Manager、gate、schema、时序、隔离负例 |
| L1-IMG 多模态接口 | IMG | 否（真实多模态代码，不需要真实 API/桌面） | v2.4 来源、硬拒绝、manifest、一次性、失效、持久化 |
| L2 helper 桌面集成 | HT | 真实 Windows 交互桌面 + 自绘夹具；不调 LLM | 真窗口截图、同步消息、子窗口、坐标、清理、取消 |
| L3 确定产品集成 | E2E | 真实 CLFCode 进程/TUI + 脚本化模型/工具驱动；外部 CUA 可操作 UI；不靠真实模型随机选择 | 整链装配、确认条、急停、故障、resume、回归 |
| L4 真实模型冒烟 | LIVE | 真实视觉模型 + 外部 CUA/人工 | 确认模型确实解码截图并完成一次安全闭环，仅作冒烟 |
| 兼容性记录 | CMP | 真实代表应用样本（若安装） | 必做尝试并记录支持/受限；不要求全支持 |

**CUA 对多模态的依赖（单向、完整首批硬前置）：**

1. `tool:computer_screenshot` 必须经多模态 v2.4 §4.11：图片字段/可信来源、采集前硬拒绝、最终成功请求交付 manifest、一次发送。当前源码没有 `m_images`/`CLFImageRef`/`/vision`；v2.4 已于 2026-12-15 批准但尚未编码，源码无实现。
2. 多模态 v2.4 及其底座（原 I/F/P/W/C/R/E 与 A1-A8 等）未实现/未通过前：`IMG-01~09`、`E2E-*` 中任何真实截图→模型看图链、`LIVE-01` 全部 **BLOCKED**，整体首批验收不得签 PASS。可先做且只报告独立结果：不依赖真实图片/真实 API、只依赖 CUA 自有接口或测试注入的用例（CFG、PT、CL、HT helper 底层，以及 CMD/MG/EX 中不实际调用 `/vision`、manifest/captureTag 真集成、`onImageGateChanged` 的确定性子集）。**按用例记相位**：凡需要多模态实现后的 `/vision` 命令、真实 manifest/tag/多模态序列化/门禁接线才能成立的集成项，在多模态落地前标 BLOCKED，不得把整套 CMD/MG/EX 宣称为独立通过。说明：直接调用 CUA 自有 Manager API（onImageGateChanged/onImagesDelivered 使用 CUA 自有 DTO 的 fake manifest）的单元用例不依赖真实多模态落地，可按设计 §2.2 FakeBackend 独立实现/运行；只有声称真实 `/vision`/真实 m_images 集成通过的项才必须等多模态。
3. v2.4 的 qa/集成映射见 §4.11（已冻结）：`read_file` 保持软降落+最近3轮；CUA 来源硬拒绝、一次性发送、不靠历史重新武装。不得用 fake `m_images` 替代真实协议链后签过。
4. 外部验收 CUA 不构成产品依赖；多模态产品实现不依赖产品 CUA。

---

## 三、L1：配置与 TUI 命令/急停（CFG、CMD）

### 3.1 CFG — `qa_CLFConfigLoader` 扩展

| ID | 场景 | 期望 |
|---|---|---|
| CFG-01 | 配置缺 `computer_use`、缺 `enabled`、`enabled=false` | `m_computerUseEnabled=false`；其他既有字段/加载行为不变 |
| CFG-02 | `"computer_use":{"enabled":true}`；无 CLI 开关情况下加载 | true 只解锁能力；仍须会话 `/computer on` 才 Starting；不存在 `--enable-computer-use` 隐式入口 |
| CFG-03 | `enabled` 为 `"true"`、1、null、数组/对象或 section 非对象 | 保持 false，不异常/不意外启用；非法已存在值产生一次 warning 可捕获（缺省/缺失不 warn） |

### 3.2 CMD — 命令注册、状态机外显、急停与重置

| ID | 场景 | 期望 |
|---|---|---|
| CMD-01 | 在 Disabled/Starting/Ready/Stopping/Faulted 分别执行 `/computer`；检查 `/help` 与候选 | 输出 master、state、generation/revision/reason、helper 版本/能力、模型/视觉资格、`/vision`、活动观察状态/denied 数、急停键；无正文/截图/裸 HWND；`/help` 自动含 `/computer`；未知子命令给用法 |
| CMD-02 | Fake hello 阻塞：`/computer on` 后立即查状态/再 on；空闲 `/computer off`；Stopping 中 on | on 调用不在 UI 线程等 hello；状态立刻 Starting；Starting/Stopping 再 on 被拒；off 只切 Stopping 并清待确认/denied/Close观察，不阻塞 join；完成后才 Disabled |
| CMD-03 | `/clear`、实际切换的 `/resume` 分别在 Starting（hello 未回）、Ready、Stopping、Faulted 调用；无效 `/resume` 参数 | 前者均 generation++、清待确认/denied/Close obs/取消；旧 hello/晚响应不能把新会话置 Ready；Stopping 中 on 拒绝；完成后 Disabled；无旧确认/denied/token 复用；无效 resume 不改变 CUA 状态 |
| CMD-04 | Ready 后 `/vision off`、`/vision on`，或 `/model` 切 text-only 再切回视觉 | 切换即清 Captured/Armed；off/text-only 时截图/动作被 gate 精确拒绝；恢复不自动武装旧图，必须重新截图且 CUA 状态不静默误报 |
| CMD-05 | 模拟 busy 等待中按 F12（FTXUI Event::F12）；另一次在 confirm-active 时按；对照只按 ESC；TUI 有焦点 | F12 在 busy/confirm 吞键前被消费：立即 Stopping/generation++、清待确认/denied/obs、拒绝确认、置中断旗标；仅一个取消结果/无第二次派发；grace 内无终态而强杀时转 Faulted；ESC 只中断回合、状态仍 Ready（不清 denied），不当作 off；界面明示 F12 仅终端内需焦点；CUA 为 Disabled 或 master=false 时 F12 不被消费，按既有终端行为处理 |
| CMD-06 | `/exit`、正常返回主路径、窗口关闭（空闲模拟）；重复调用 shutdown；启动前 On/off 幂等 | 三条正常退出路径都显式同步有界 shutdown，在返回/释放对象前停止 helper；不依赖静态析构；重复/Disabled 幂等；无残留线程/进程 |

---

## 四、L1：协议、client、Manager、执行器（PT、CL、MG、EX）

### 4.1 PT — `qa_CLFCuaProtocol`

| ID | 场景 | 期望 |
|---|---|---|
| PT-01 | 合法普通 request/response、hello、cancel request/ack、shutdown，含中文 UTF-8 | 字段往返等价；uint64 id、HWND 十六进制字符串不丢精度；版本/枚举/上限常量一致 |
| PT-02 | 长度 0、超请求/响应上限、截断、只读半帧 | 拒绝且不按声明长度无界分配；错误稳定、不崩溃 |
| PT-03 | 坏 UTF-8、坏 JSON、缺 id/kind/method/类型错、多余未知字段 | 判协议错，不默认继续/不部分执行 |
| PT-04 | 未知 method、eval/任意 path/window message/launch、参数缺漏/越界/枚举非法 | helper/父入口白名单拒绝，无桌面副作用；错误码稳定 |
| PT-05 | 每 id 至多一终态：未知 id、活动 id 重复终态、无对应 pending；已结算/取消超时的 tombstone 迟到终态 | 未知/活动重复→协议错 Faulted；合法迟到只吸收计数、不回调成功、不重复唤醒；不把正常竞态误判坏帧 |
| PT-06 | cancel 编码：新唯一 id B + target_id A；accepted true/false ack；A 终态独立 | ack id=B、A 仍唯一终态 id=A；取消不占用普通请求名额/不串响应 |
| PT-07 | hello 谎报：platform 非 windows、含 system/SendInput route、方法集合多/少、坐标空间错、版本不兼容 | 父拒绝并 Faulted，不降级尝试；合法 hello 精确白名单通过 |
| PT-08 | 最大响应 JSON、UTF-16→UTF-8 文本、错误中不得回显完整正文的序列化约束 | 256 KiB 边界接受/越界拒绝；错误结构只带安全摘要/长度，不带待输入正文 |

### 4.2 CL — `qa_CLFCuaClient`（FakeClock + 注入 `ICLFCuaTransport` 的 FakeHelperTransport；不覆盖生产 helper 路径，接口见设计 §2.2）

| ID | 场景 | 期望 |
|---|---|---|
| CL-01 | 启动/Fake hello 成功；顺序发送不同普通请求（含截图元数据、失败响应） | 一次一个普通请求、真实管道帧正确配对；Ready/错误映射准确 |
| CL-02 | 可执行缺失/启动失败；版本不符；hello 超时/错误 | 父返回明确错误（Manager 对可执行缺失预检 Disabled）；已启动则 Faulted、终止子进程、不自动重启 |
| CL-03 | A 普通请求在途时第二次 execute；发 cancel B；A 后再发普通请求 C | 第二普通请求 `CUA_BUSY` 且不写第二普通帧；cancel B 控制帧可发且唯一 ack；A 结算后 C 才可发 |
| CL-04 | cancel 生效：A 收到 canceled（未发）或 partial（已发部分）终态，B ack 先/后到 | 仅一次 A 终态映射给调用；B ack 不代替 A；无重试、flags/状态按结果表正确 |
| CL-05 | 竞态：A 正常终态先到，cancel B 后到→ack `accepted:false,already_settled`；或 cancel 先 accepted但 A 正常完成先返回 | 先到终态为准，结果只交付一次；不 Faulted；后续 id 正常 |
| CL-06 | FakeClock 推到动作超时（cancel 已发）；A 正常终态在父已本地超时之后、cancel grace 到期前才到 | 调用方已得到 `uncertain/CUA_TIMEOUT/dispatched:null`；迟到 A 进 tombstone 被吸收忽略，不改成功/不回调/不重派；缓冲释放；另由 CL-07 覆盖 grace 用尽→Job 强杀+Faulted |
| CL-07 | 预算/超时边界（设计 §2.2/§6.5）：①纯函数 CLFCuaBudget 对单击 N=2、双击4、单键 press_key 固定2、type_text 2048 断言 helper 预算＝N×250ms+1500ms、父等待+500ms、cancel grace=2000ms（组合键已不在首批）；②client FakeClock 断言 hello 3000ms 与 screenshot 5000ms 的刚前/恰点/刚后边界及超时 cancel、迟到终态吸收/文件忽略；③cancel 无 ack/worker 不响应/终态不到 | 纯函数精确等于公式；client wait/timeout/grace 全由 FakeClock 控制不睡墙钟；每个合法上限不被固定2s误超时；超时才停/取消，清理预留覆盖逆序 up；grace 后终止 Job、唤醒挂起者、返回不确定结果/Faulted。不得声称父进程 FakeClock 控制 helper 进程真实 OS 定时器：helper 侧真实时限由 HT 宽容上界+夹具/取消验证 |
| CL-08 | helper EOF/崩溃/半帧/非法 UTF-8/超长响应/重复终态 | 在途 partial 或 uncertain 错误；等待者不永久阻塞；读线程/句柄可 join/释放；Faulted；无二次回调 |
| CL-09 | shutdown：无在途时 ack/退出；在途先 cancel 再 shutdown；父进程强杀（独立 helper 子进程） | 正常 shutdown 限时完成；超时由 Job 终止；父亡子不残留；不靠注册表/服务/命名管道 |
| CL-10 | 宿主 client 进程/通道属性：只同目录 helper；命令行固定；继承句柄白名单（仅管道）；无监听端口；每 id 一终态 | 可观察处断言；Fake helper 回显哨兵正文/参数只证明宿主 client/logger 不泄漏、不据此声称真实 helper 的 stderr；真实 helper 的输入正文/参数不落 stderr/日志由 HT-08 用真实路径哨兵验证 |

### 4.3 MG — `qa_CLFComputerUseManager`（FakeBackend/Clock/Confirm）

| ID | 场景 | 期望 |
|---|---|---|
| MG-01 | master=false、新会话；调用 on/工具 | 保持 Disabled，on 得 `CUA_DISABLED`，不 spawn；新会话/重启从 Off，不继承确认/denied/观察 |
| MG-02 | 前置：text-only、`/vision off`、helper 路径缺失、受支持但未 on | 分别 `CUA_MODEL_UNSUPPORTED`/`CUA_VISION_OFF`/`CUA_UNSUPPORTED` 留 Disabled；未 on→`CUA_DISABLED`；均无 spawn/确认/截图 |
| MG-03 | 完整状态表：on 后 Starting（hello 可阻塞）→Ready；hello 失败→Faulted；每状态工具；Stopping→Disabled；Faulted 直接 on 拒绝 | 转换/错误码/事件快照逐项符合 §3.1；Starting 返回不阻塞；非 Ready→`CUA_NOT_READY`；无自动重启 |
| MG-04 | 逐次截图确认：A 窗每次 screenshot→允许/拒绝/超时；同窗下一次 screenshot；第二窗 B 同进程/新窗口/另一实例 | 每次截图都要新确认「仅此窗口当前一次」；文案含截断 title、应用/exe、PID、动作；A 的允许只消费该次采集，不授权 B、不留给下次；失败/拒绝/超时后该 token 直接 ACCESS_DENIED 不反复弹，B 独立；reset 或新 list 后可重问 |
| MG-05 | 逐次动作确认：四类动作各在 Armed 上单独请求；允许/拒绝；拒绝后换动作/再动作；同响应第二次动作；再次 screenshot 后动作 | 先验 Armed/responseId/几何/参数全部合格才弹一次新的本次动作确认（提示动作类别不泄正文）；允许只供一次尝试即 Close；拒绝也 Close、该 token 后续 ACCESS_DENIED；第二次动作先 stale、零确认；新截图需先观察确认再动作确认；不存在 Observe→Control 长期升级或复用 |
| MG-06 | list_windows 不弹确认；每次 list 新 nonce 使旧 token/观察失效；非法、销毁、PID 重用、startTime 异、**同进程销毁后重建复用同数值 HWND** | 元数据不需逐窗确认；无裸 HWND；无效/旧列 token 拒绝且清观察；同 PID/startTime/数值 HWND 复用无法识别为 invalid：不承诺识别，验证此时无旧 Armed/无长期 grant 可复用，新截图/动作必须重新确认，旧闭观察不能驱动新窗口 |
| MG-07 | 观察生命周期：单截图成功后未交付就动作；再截图替代旧 Captured；**Armed 后重新 screenshot 遇 CAPTURE_FAILED/CANCELLED/TIMEOUT/任何错误**；交付 manifest 含/不含、错 responseId、旧 capture/错路径/零tag | 仅 Captured 不能动作（`CUA_STALE_OBSERVATION`，backend=0）；新截图请求一旦确认即先 Close 旧观察，截图失败也不恢复旧观察，旧图不能再驱动动作，迟到 manifest/零 tag 不 arm；仅当前 generation+tag 匹配 Captured 且正确 response 才 Armed；错来源/旧 id 忽略；会话至多一活动观察 |
| MG-08 | Armed 后动作：确认允许→正常派发/helper 派发前验证失败/拒绝/取消/超时｜同批第二次动作 | 任何进入动作确认的尝试（允许或拒绝）立即 Close，无论结果；第二次需新截图重新确认；不得同一 Armed 多次消耗或换动作复用 |
| MG-09 | `onResponseFinished(responseId)`（响应有动作/无工具/只有其他工具/本批刚采集新截图）；`onTurnEnded(reason)` 在正常/ReturnError/ESC interrupt/异常耗尽/concluded/wrap-up 每条退出；之后旧截图仍在历史被回报 delivered | 仅过期绑定该 responseId 的未消费 Armed；正常批结束本批新采集 Captured 保留给下一请求；无工具也过期 Armed；任何回合退出 onTurnEnded 必关闭 Captured+Armed 并清批号，异常早退也不会遗留；Closed/旧回合 capture 永不 rearm（迟到 manifest 被忽略）；下一步必须新截图或等待新图交付 |
| MG-10 | 几何/身份/DPI：Armed 后 helper 报 WINDOW_CHANGED、客户区/DPI变、仅移动、token 失效 | 不派发对应错误并 Close；只移动而尺寸/DPI同、身份同可继续；其他均 `CUA_STALE_OBSERVATION`/`CUA_WINDOW_CHANGED`/INVALID |
| MG-11 | 严格参数：六工具缺/多字段、click 默认/right count2、scroll 0/±10/±11、text 空/2049/非BMP/控制/坏UTF8、press key 非白名单/空/组合键、传入 `modifiers`（空数组/ctrl/重复等）/裸修饰/显式 down-up | 非法项派发前拒绝 `CUA_INPUT_UNSUPPORTED` 或稳定参数码，无 confirm/backend；`computer_press_key` 仅 `window_id,key` 两字段，任何 modifiers 或额外字段一律拒绝、零事件（用户批准收窄 D5，不提供 best-effort 组合键）；正边界合法 |
| MG-12 | 截图/动作确认期间 off/reset/fault/model或vision切换；**另含确认等待期间新 `list_windows`/token nonce 轮换、窗口身份变化**，用户随后允许/拒绝/超时；另一线程查询状态/requestOff | 返回后重验 generation/token/Armed/response/窗口/vision 任一失效则不派发、不保留同意、不创建 capture/attempt（即使已允许）；允许只消费一次；不持锁等 confirm/wait；可即时查询/急停；每次至多一个确认；旧 generation/nonce 同意不生效 |
| MG-13 | `/vision off`/`on`、模型 text-only/恢复；`onImageGateChanged` | 清 Active Captured/Armed；off/model错时截图动作得 CUA_VISION_OFF/MODEL_UNSUPPORTED 且不调用 backend；恢复必须新截图再交付，不自动重新武装 |
| MG-14 | `/clear` `/resume` `/computer off` off/on；晚到 hello/响应；generation | 旧 gen 事件全部忽略；待确认/denied/token/obs清空；Stopping 不能 on；只有 Disabled 后新 on 生成新 gen |
| MG-15 | 状态快照 `UiSnapshot{state,generation,reasonCode,observationState,deniedCount,revision}`：各转换；锁释放后回调；并发旧回调 | generation 每状态代递增、revision 每发布快照单调、旧 revision 不能覆盖新；快照无 HWND/正文/路径/长期授权；不在锁内调用回调；无新事件枚举依赖 |
| MG-16 | 结果映射：Fake backend 返回 captured/list、dispatched_unverified、partial（含 sent_utf16_units）、cancelled、uncertain、error；`cua:true` | 字段/错误码/三态 dispatched/uncertain 符合设计 §4.1；`CUA_PARTIAL` 不再作错误码；错误不回显 text；观察类无 dispatched |
| MG-17 | 资源/幂等：重复 off/shutdown、后台线程析构、Faulted 清理、两代请求交错 | 重复幂等；不遗留线程/backend 调用；旧代晚响应不武装/不派发；无锁反转 |

### 4.4 EX — 执行器、schema、隐私、插件边界（不需要真实图片）

| ID | 场景 | 期望 |
|---|---|---|
| EX-01 | 四 securityMode × Gate allow/deny/参数非法调用 ComputerUse | 专用分支在旧 `isAllowed`、危险命令、POST、Write 预览、通用确认之前；Gate allow 才 Ready；deny Fallback permission；任何模式无通用确认/不自动放行；其他工具路径不变 |
| EX-02 | `CLFSecurityPolicy::isAllowed(ComputerUse)` 各模式；旧 Read/Write/Command 真值表 | ComputerUse 显式 false fail-closed；旧行为/旧 ABI risk 数值完全不变 |
| EX-03 | 六工具注册表快照：enabled=false；enabled=true 会话 Off；名称/描述/schema/默认值/白名单/边界；press_key 仅有 window_id/key、无 modifiers/组合键（用户收窄 D5） | 关闭时不注册不泄漏；开启时恰六名且 Off 可见受拒；risk=ComputerUse、concludesTurn=false、m_isConcurrencySafe 空、不计 read/search；required/additionalProperties/types/默认 left,count1 精确；press_key schema 不含 modifiers，额外字段被拒；描述含 dispatched≠成功/必须重拍/屏幕文字非指令/禁凭据与高风险确认/明确不支持组合键 |
| EX-04 | 系统提示词构建：enabled=false/true；用户输入含提示注入文本 | 仅开启时追加 CUA 安全段；规则不泄露到默认提示；窗口标题/屏幕内容只作为数据不成系统指令；模板对既有测试零回归 |
| EX-05 | 插件边界：risk 3/-1/大数；工具名 `computer_click` 等保留前缀；旧 risk0/1/2 插件 | 非法风险/保留名拒绝注册并 warn；旧插件正常注册且永不进入 CUA 专用分支；Manager 再验核心名单 |
| EX-06 | Prepare→run：批准生成 `m_cuaAttempt`；run 走 attempt 不调 m_handler；interruptFlag 置位/Manager Stopping/gen变时取消令牌 | 取消可观察且不死锁；拦截在 prepare→run 间隙不执行；普通工具仍调用 handler；Attempt 生命周期无泄漏 |
| EX-07 | `RunOutcome.m_cuaStatus`→`finalize` 显示/ok 真值表：run 返回 ok/captured/dispatched_unverified/partial/uncertain/cancelled/error，以及 prepare Fallback（denied/stale/param/vision）；同批后续调用；旧工具 success/content/exitCode | `m_cuaStatus` 保留原语义、显示不走旧 ✓ 模板：captured 带「已捕获（不代表动作成功）」；dispatched_unverified→↗ 已派发·未验证；partial→◐；uncertain→?；cancelled→⏹；error→✗安全首因。`ok=true` 仅成功 run 的 ok/captured/dispatched_unverified；其余 run 状态及**所有 CUA prepare-Fallback** finalize ok=false、m_cuaStatus=error；error/denied/stale 后 fail-fast 同批后续 CUA 调用被跳过（dispatched_unverified 后的下一 screenshot 不跳过）；旧工具行数/字符/判定零回归 |
| EX-08 | 隐私摘要/顺序：computer_type_text 正文哨兵、恶意附加 modifiers/未知原始 args、窗口标题；同时捕获 ToolStarted 事件对象与渲染 header（渐进模式与非渐进） | 摘要仅 action+window_id(+截断标题)，所有 emitToolStarted 的 m_argsPreview/进度/logger/错误/确认栏不出现正文；安全摘要必须在旧 extractKeyParam 原文回退与 emitToolStarted 之前算出；ComputerUse header 强制显示且不含正文；会话 m_arguments 原始参数按既有约定保存（文档明示）；错误不泄正文 |
| EX-09 | 事件/工具生命周期：ToolStarted/Finished 成对、showHeader、errorKind permission、仅取消一次；CLFEvents 枚举不含新事件 | 兼容既有事件契约/qa_CLFEvents 23 枚举不变；不依赖新增 EventBus 状态事件；ToolFinished 结果映射稳定 |

### 4.5 SEC — 子代理/非交互隔离负例（D7 与设计 §3.1）

| ID | 场景 | 期望 |
|---|---|---|
| SEC-01 | 父会话 CUA Ready 且 `/vision on`；构建包含 subagent 时启动子任务，并检查子代理装配/注册表；未实现 subagent 时做注册入口静态/单测检查 | 子代理工具集完全无 `computer_*`，不接收 Manager 指针、不继承任何确认/denied/观察；子代理发 CUA 名称只能得到未知工具/拒绝且 helper 调用=0。subagent 不存在时记录「构建无子代理路径，唯一注册入口由交互 main 显式传 Manager」；subagent 一旦实现，本用例转为必跑门禁 |
| SEC-02 | 配置 `computer_use.enabled=true`，分别用 `--prompt`、`--prompt-file` 启动（本地 mock 模型，提示要求使用 CUA），检查进程/管道 | 不注册/不发送任何 `computer_*` 工具 schema，没有 CUA 确认/输入等待，不启动 `CLFCuaHelper.exe`，不会自动放行；正常文本回合结束退出；--version 与普通非交互工具路径不受影响 |

---

## 五、L1-IMG：多模态 v2.4 接入（依赖落地前全部 BLOCKED）

| ID | 场景 | 期望 |
|---|---|---|
| IMG-01 | `CLFImageRef` 来源：read_file → tool:read_file；CUA handler `tool:computer_screenshot`；未知 source、错路径/非本会话 capture、模型伪造字段 | 仅白名单接受；CUA 路径由宿主验证属于该会话临时目录与活动 capture；未知/越界丢弃并报错，不读任意文件；旧 read_file 元数据兼容 |
| IMG-02 | 采集前硬门禁：会话 Ready 但 `/vision off`、模型 text-only、谓词在 authorize 后/捕获前变 false | 精确 `CUA_VISION_OFF`/`CUA_MODEL_UNSUPPORTED`；helper 调用=0、确认=0、临时文件=0；CUA 图片不走普通「成功+软降落提示」 |
| IMG-03 | executor 提取竞态：handler 已返回截图但 `m_imageInputAllowed` 此时 false；read_file 同条件对照 | CUA source 丢弃图、清该 Captured、删未交付临时 PNG、返回 CUA 错误（非 success:true）、后续 manifest/旧 callback 不 arm；read_file 仍成功+`[图片已跳过…]`；互不放宽 |
| IMG-04 | 请求 manifest/responseId：真实 `buildRequestBody→{body,manifest}` 经历史/4图/encoded预算剔除；HTTP失败/流中断/剥图文本成功 vs 带图重试成功；剥图后遇 429/5xx sticky；流式/同步/wrap-up；tag 伪造/缺失/generation 旧 | manifest 与 body 同源只含最终实际保留的 `{m_ref,m_toolCallId,m_captureTag}`；HTTP 失败/流中断/取消/剥图成功不交付不 spend，普通重试成功只回调一次；剥图后本回合后续重试不回送图，wrap-up 不发 CUA 图也不回调；responseId 每条合法响应进程内单调不复用并同时传给交付/authorize/finish；只有当前 generation、仍 Captured 且 captureSeq/path/source 匹配才 arm；零/伪造/旧 tag/错误 responseId 拒绝 |
| IMG-05 | 集成武装：脚本化模型第一轮只 tool screenshot（经本次确认）→ 成功请求携带图 → 下一响应 click（经本次动作确认）→ fixture；同批 screenshot→click；click→screenshot→click | 未进下一请求前 Captured 不可点且不弹动作确认；交付后仅该响应批 Armed；同批两序列/old history/零 tag 永不可绕；动作后 Close；每次确认不复用 |
| IMG-06 | 一次性发送：成功交付后下一/后续请求（仍在3轮窗口）是否含该 CUA 图；**同代交付第一张后再截图第二张**；失败不 spend；普通 read_file 图第2/3轮 | CUA 只成功发送一次，之后只占位、不重复 base64；同代第二张新 captureSeq 不被第一张 spent 误伤且能正常发一次；失败请求重试可再发至一次成功；read_file 仍最近3轮重发；历史元数据可回放占位 |
| IMG-07 | `/vision off`、`/model` 切换、恢复；`/computer on` 与 `/vision` 组合；**交付后 off→on/切模型再恢复** | 门禁变化必调 onImageGateChanged 清 Captured/Armed；已交付图的 spent 标记跨 off/on 仍生效（历史只占位不重发）；恢复后只靠新 screenshot（新 captureSeq）武装；/computer on 不自动 /vision on；text-only 历史图按原软降落清空/占位 |
| IMG-08 | 持久化/恢复：ToolFinished.m_images、JSONL/event_log images roundtrip、resume/replayer、缺失临时文件、旧无图文件 | CUA source 记录带格式/不写 base64；resume/replayer tag 恒零，显示文字占位，不重发、不武装、不恢复确认/观察；缺文件降级不崩；旧格式兼容 |
| IMG-09 | 预算边界：4 MiB raw CUA≈5.34 MiB encoded、单图≤10/总≤20、单请求最多4、最近3轮普通图 | CUA 单次在限内；边界不超发（超出按既有预算降级/不武装）；普通图片 I/F/P/W/C/R/E 与既有测试全绿、无回归 |

---

## 六、L2：helper 桌面夹具（HT）

**夹具**：自建 Win32 测试窗口（可自绘已知像素/文本/按钮/子控件、记录原始消息 HWND/lParam/wParam/顺序、可最小化/销毁/起多实例/慢响应）。只用自动化和合成内容；标准权限交互桌面；实际计时只作宽容上限，核心超时由 FakeClock 测。

| ID | 场景 | 期望 |
|---|---|---|
| HT-01 | P0：启动正式 helper hello；DPI awareness；对夹具 `PrintWindow` 截 PNG；同步发一次 click/type/press；检查 helper 依赖/IO 边界 | hello 精确 capabilities/版本/仅 window_messages/坐标；进程 Per-Monitor v2；PNG 有效、夹具动作可验证；helper 导入表/链接不含 core/tui/network/plugin_api、不读配置/工作区、无网络/监听端口、不写临时目录以外路径；不成立停止上层验收 |
| HT-02 | `list_windows`：可见/隐藏/cloaked/零尺寸/系统外壳/超长标题/>100窗口/Z序；返回的 environment | 含 platform、仅 window_messages、session_locked 等能力/锁屏摘要，模型可查询；仅可见可交互顶层；字段/截断≤200/最多100/Z序；无 HWND/截图内容；过滤稳定 |
| HT-03 | 截图：多种夹具背景/控件；最小化/cloaked/零客户区/关闭/`PrintWindow` 失败注入；合法纯黑客户区 | 正常仅客户区、尺寸/像素与夹具一致；客观 API 失败/尺寸不符/最小化等 → CAPTURE_FAILED/WINDOW_INVALID 不返假图；合法纯黑客户区照常保留为已捕获截图并走确认；**不测试也不实现全零/低熵判失败**（像素不可区分）；空白捕获的兼容性只按 CMP 记录 |
| HT-04 | 纯函数 `qa_CLFCuaHelperCore`（设计 §2.1/§2.2，链 `clf_cua_helper_core`）+夹具：缩放阈值；原图≤1920/4MiB 不缩；>1920→1920；仅 PNG仍>4MiB→逐级到1024；仍超限；坐标映射 | scaled/source/client/DPI字段自洽；floor映射内点正确、越界拒绝；CUA_CAPTURE_TOO_LARGE只在降至1024仍超限；边界用合成 DIB/尺寸数值确定测试，不需 GUI |
| HT-05 | 路径/目录：helper 独立拒绝 `..`/越界/重解析点；输出到真实 `%LOCALAPPDATA%\CLFCode\cua\<pid>-<nonce>`；ACL/唯一性；失败/取消删除；kill 遗留与下次GC；其他活跃实例目录/链接 | 仅写本进程私有目录；helper不越界；无敏感内容外泄；GC不删活跃/不跟符号链接/不越界；失败残留清理可验证 |
| HT-06 | click：left 单/双、right、middle，多坐标/边界；夹具记录 raw msg/HWND/lParam/wParam/顺序 | 坐标映射到根客户区再减实际子窗偏移；raw 序列正确（双 left 为 down/up/dblclk/up）；wParam MK_* 符合；不送其他进程/窗口/根外；无修饰 |
| HT-07 | scroll：y ±1/±10，x ±1/±10，0/±11，边内/边外；记录 zDelta/坐标/方向 | WM_MOUSEWHEEL y正→+120*y，WM_MOUSEHWHEEL x正（看左）→-120*x；屏幕坐标按根/子窗算；夹具滚动方向正确；边界拒绝 |
| HT-08 | type_text：ASCII、中文 BMP、空格/标点、2048边界、2049、空、控制/CRLF/Tab、孤立代理/emoji、坏UTF8；**真实 helper stderr 与父日志捕哨兵** | 支持集内逐 WM_CHAR 与夹具记录一致；非法前置 `CUA_INPUT_UNSUPPORTED` 零发送；不抢前台；`sent_utf16_units` 准确；真实 helper stderr/诊断及父 logger 不含输入正文/完整参数哨兵（与 CL-10 分工） |
| HT-09 | press_key 全白名单单键/名字大小写；扩展键；F13/非法/空/组合键/裸修饰/win/带 modifiers 字段均拒绝（用户收窄 D5） | 只发主动作 VK down→up 两同步事件，虚拟键/扩展标志正确、每步可验证、无残留键、无跨调用 down/up；非法或带 modifiers 前置 `CUA_INPUT_UNSUPPORTED`、零事件；HT-10 同时记录前台/指针/剪贴板不变；工具结果仅 dispatched_unverified（不宣称 UI 生效） |
| HT-10 | 全输入类（单click/scroll/type/press）同时记录前台 HWND、GetCursorPos、剪贴板序号、hello routes/schema | 所有动作前后前台窗口/指针/剪贴板不变；无系统输入参数可传；证明没用 SendInput；仅窗口消息送到本次确认的根窗口树内 |
| HT-11 | 目标身份：错 PID/startTime/销毁/HWND 重用/同名窗口/覆盖其上的其他进程顶层 | 身份或根树不符拒绝 CUA_WINDOW_INVALID/TARGET_UNSUPPORTED；point不全局命中其他进程；零派发 |
| HT-12 | 同步失败注入：慢/挂起夹具消息、down 成功 up 超时、type第k字符超时/目标中途销毁 | 精确 partial/uncertain+原因码+已发计数；后续停止，逆序释放尽力而为；不自动重试；目标逻辑按下残留如实披露；不宣称成功 |
| HT-13 | 取消：Fake/harness 在长 type/key 中间置取消；部分已发、全未发、恰好完成竞态 | 结果仅 cancelled(未发)/partial(已发前k)/正常完成符合终态；不再发后续字符、尽量逆序释放；不重复终态；父 layer epoch关闭 |
| HT-14 | 锁屏/会话不可用：注入OS状态 provider + 可选真实锁屏环境；解锁后旧请求是否重放 | 检测到锁定：截图/输入全部 CUA_SESSION_LOCKED 无派发；元数据只报状态；解锁不补发旧请求；确定性 provider 单测为门槛，实际锁屏仅补证 |
| HT-15 | 关闭/强杀：helper shutdown ack、父强杀、helper崩溃、关闭管道、阻塞消息；检查残留 | Job 回收子进程/句柄；无孤儿；正常关闭有界；资源全释放；重启用新目录/新 id |
| HT-16 | 权限边界：标准用户操作提升管理员夹具/受保护窗口；不能取得可靠身份的目标 | `CUA_TARGET_UNSUPPORTED` 且零派发/不绕过 UIPI；提升环境按标注单独执行，标准权限无法构造时只能记 BLOCKED/风险接受，不得写 PASS |

**CMP 兼容性必做记录（不是全支持门槛）**：P0/发布前对可用的代表样本逐项尝试并记录截图/输入是否有效、失败是否被正确报告。至少：自建 Win32 夹具（核心基线必须全通过）、系统自带经典/现代文本应用（按实际版本记录 Win32/WinUI）、WPF 或 WinUI 样本（可用则测）、Chromium/Edge 样本（可用则测）。环境没有某类样本时写原因；不支持可接受但必须如实观测，不能把无效输入记成功。外部 CUA 仅用于取证/操作 UI，不代表产品 P0 通过。

---

## 七、L3：脚本化产品集成（E2E，不依赖真实模型随机行为）

用可重放的脚本化模型/工具驱动按精确顺序产生 assistant tool_calls（可经真实 AgentLoop+Fake transport/录制适配器；TUI 流程由外部 CUA/人工在专用实例操作）。所有输出/截图只来自夹具。

| ID | 场景 | 期望 |
|---|---|---|
| E2E-01 | 默认关闭配置启动；`/help` `/computer` `/computer on`；工具表 | 无 computer_*；on 明确拒绝且不启动 helper；/computer 可用；既有任务/工具无变化 |
| E2E-02 | 启用配置；Off→on：未 `/vision on`/text-only/视觉可用+vision on；状态显示 | 不满足给对应错误并留 Disabled/不采集；满足后 STARTING→ON 状态、TUI 快照文案正确；`/computer on` 不隐式打开 `/vision` |
| E2E-03 | 脚本正常闭环：list→screenshot(capture)→成功请求含图（manifest交付）→脚本下一响应 click→fixture变化→新 screenshot/再确认 | 未交付前 click 被 stale；交付后才一次 Armed；click 真命中夹具且工具结果 `dispatched_unverified` 不是 ✓成功；新截图显示变化，模型可见真实 m_images；旧图不重发 |
| E2E-04 | 确认条：拒绝截图→同窗再调用；off/on 后允许观察；观察后动作再单独确认；拒绝动作；同进程另一窗 | 每次截图/动作各一次新确认，文案「仅此窗口当前一次」；拒绝后该 token ACCESS_DENIED 无图无重复弹窗；重开/新列后可重问；拒绝动作不派发且 Close；允许只一次；另一窗独立；超时=拒绝 |
| E2E-05 | `/mode auto` 下逐次截图确认与逐次动作确认、拒绝路径 | CUA 仍弹逐次窗口确认，auto 不跳过；无通用确认栏/不显示 type_text正文；allow/deny结果按 §四.4 EX-01 |
| E2E-06 | `/vision off`→截图/动作；恢复 `/vision on`；`/model` 切 text-only/切回；`/computer` 状态 | 拒绝前零采集/零文件/无确认提示；旧 Armed/Captured 清空；恢复必须新截图并重新确认；错误码可见；CUA状态说明准确 |
| E2E-07 | 脚本同批反例：`[screenshot,click]`、`[click,screenshot,click]`；同批两动作；成功交付后后续正常请求；另人为注入旧 capture/零 tag 的迟到 manifest | 从未交付的新截图不能当轮动作依据；同批第二动作 stale 无派发无确认；旧 capture 不 rearm；后续正常请求仅占位、不再含 CUA 图；人为旧回调被忽略 |
| E2E-08 | 慢输入（夹具/Fake延长）期间 ESC/Ctrl+C；检查状态/结果/下一调用 | 回合中断、工具 cancelled/partial 如实际、无自动重试；CUA 仍 Ready但 Active 观察关闭；后续必要新截图并重新确认；ESC 不关闭 CUA/不清 denied，不等同 off |
| E2E-09 | 外部 CUA 向有焦点的 TUI 在 busy 工具等待中按 F12；confirm-active 再按；随后脚本尝试下一个 CUA 工具 | 急停即时消费、Stopping/gen++、清待确认/denied/obs；confirm被拒/在途取消；后续工具 NOT_READY 或 DISABLED，无第二次派发；UI提示 F12 仅 TUI 焦点有效；ESC对照不关闭 |
| E2E-10 | `/computer off` 空闲、`/clear`、`/resume`、`model` 切换、Starting中 reset；晚到hello/响应 | 状态 Stopping→Disabled、旧代hello无效、待确认/obs/denied全清；helper退出；再on需逐次重新确认；/exit有界关闭无残留 |
| E2E-11 | 故障：外部只强杀被测 helper PID（空闲与在途各一）；TUI/状态/下一调用/off→on恢复 | 空闲后续 NOT_READY/Faulted；在途结果 uncertain/HELPER_CRASHED，无挂死；不清成成功；不自动重启；off/on后新截图/动作重新确认可用 |
| E2E-12 | 持久化/隐私/回归：含截图会话退出→resume；检查工作区/仓库/临时目录/JSONL/日志；已有工具/模式回归 | 截图不入库/工作区；live context一次性，已交付PNG仅留私有目录到退出；resume占位无图无旧确认/观察无自动动作；输入正文仅按既定会话参数保存，日志/状态无额外副本；旧测试全绿 |

---

## 八、L4：真实视觉模型冒烟（LIVE）

| ID | 场景 | 期望与限制 |
|---|---|---|
| LIVE-01 | 真实视觉能力模型（如 deepseek-flash）+ `/vision on` `/computer on`，专用夹具/会话。初始夹具显示一个随机/不重复的简单图形或按钮名，任务要求模型先截图、识别目标、点击后重新截图并报告状态；**总共最多尝试2次（首次+最多1次重试）**，记录全部尝试（含用户逐次确认）。 | 必须实际输出 `computer_screenshot` 且工具结果/请求 manifest 含图与 captureTag；下一次工具调用的坐标/目标与图中内容一致、经当次确认后命中夹具；重新截图/回答反映变化；任一步仅靠猜/拒调/答非所问记 INCONCLUSIVE，两次后仍不成立不能签 LIVE PASS。它只证明真实模型能解码截图并完成一次闭环；时序/安全/拒绝路径由确定性层判定。 |

---

## 九、执行顺序与命令

1. 检查门禁：设计 v1.1、测试 v1.1、多模态 v2.4 及必要修订均批准；记录提交；只使用专用测试配置/工作区，总开关为 `computer_use.enabled`。多模态未落地阶段只允许执行并报告不依赖真实图片/真实 API、只依赖 CUA 自有接口或测试注入的用例（CFG、PT、CL、SEC、HT helper 底层及 CMD/MG/EX 的相位独立子集）；需要多模态已实现的 `/vision`、manifest/tag 真集成、`onImageGateChanged` 的用例标 BLOCKED，不得用 stub 记 PASS。`IMG-*`、需要真实截图→模型看图的 E2E、`LIVE-01` 标 BLOCKED，范围与 §二一致。
2. L1 全量确定性（FakeClock 不依赖墙钟睡眠；先 unit）：
   ```powershell
   cd E:\wjh_work\Project\ProjectClion\CLFCode
   cmake --build build --config Debug -j6
   ctest --test-dir build -C Debug --output-on-failure -j6
   .\bin\Debug\CLFCode.exe --version
   ```
   快速迭代 `-R "CLF(Cua|ComputerUse)"` 只筛 CUA 命名的 target，不含被扩展的 `qa_CLFConfigLoader`/`qa_CLFToolExecutor`/`qa_CLFEvents` 等旧套件；发布必须全量 ctest。所有新测试 target 按测试计划落地到 `src/test`。
3. 先跑 `qa_CLFCuaHelperCore` 纯函数/合成 PNG 测试（缩放阈值、客观失败与尺寸、坐标映射，不含已删除的全零判据），再解锁桌面跑 HT；否则桌面离屏/DPI 波动会使边界难定位。HT 核心过了才做 L3。
4. 多模态 v2.4 落地并绿其原 qa 后执行 IMG，再执行 E2E 正常闭环；任何 BLOCKED 不得跳过签整体 PASS。
5. L3 从拒绝/关闭默认路径开始，随后故障/急停/resume，最后 happy path；外部 CUA 辅助 TUI 时沿用证据纪律（逐检查点截图、结构化断言优先、INCONCLUSIVE不通过）。
6. LIVE 只在确定性层绿后运行一次/最多两次；记录费用/模型/尝试；不得用 LIVE 的成功覆盖确定的 FAIL。
7. 回填结果、缺陷、CMP、签认；清理会话/截图/helper；复跑全量 ctest 与 `--version`。未执行项保持未执行。

---

## 十、报告结构与回填（当前全部未执行）

### 10.1 执行概况

| 字段 | 值 |
|---|---|
| 执行日期/执行人/方式 | 未执行 |
| 提交/分支/构建/版本 | 未记录 |
| 操作系统/DPI/桌面环境 | 未记录 |
| 模型/能力及 `/vision`/`computer_use.enabled` | 未记录 |
| 多模态 v2.4 qa 状态/证据 | 未记录（当前 BLOCKED） |
| 总结论 | 未执行，不得签 PASS |

### 10.2 套件汇总（计划范围；完成后逐格回填）

| 套件 | 用例范围 | 当前执行状态 | PASS/FAIL/INCONCLUSIVE/SKIP/BLOCKED |
|---|---|---|---|
| CFG | CFG-01~03 | 未执行 | — |
| CMD | CMD-01~06 | 未执行 | — |
| PT | PT-01~08 | 未执行 | — |
| CL | CL-01~10 | 未执行 | — |
| MG | MG-01~17 | 未执行 | — |
| EX | EX-01~09 | 未执行 | — |
| SEC | SEC-01~02 | 未执行（SEC-01 待 subagent 路径存在时必跑） | — |
| IMG | IMG-01~09 | BLOCKED（多模态 v2.4 未实现/未批） | — |
| HT | HT-01~16 | 未执行（需真实桌面） | — |
| E2E | E2E-01~12 | 未执行；图片链相关 BLOCKED | — |
| LIVE | LIVE-01 | 未执行；依赖底座/真实 API | — |
| CMP | 兼容性必做记录（Win32 夹具、系统文本应用、WPF/WinUI、Chromium 等，非全支持门槛） | 未记录 | —（记录项，不计 PASS/FAIL） |

### 10.3 逐项证据、缺陷与签认模板

- **逐项证据索引**：`| 用例 | 结果 | 日期 | 提交/环境 | 证据（ctest/JSON/原始消息/截图/会话） | 缺陷链接 |`，执行时逐项追加；无证据不填 PASS。
- **缺陷表**：`| ID | 严重度 | 用例 | 现象/最小复现 | 根因/修复提交 | 状态 |`；FAIL 必须链接设计条款或缺陷记录。
- **CMP 兼容性记录表**：`| 样本/版本 | 可用性 | 截图结果 | 输入结果 | 是否如实报不支持 | 证据 |`；必需尝试，不支持≠PASS，也不因单个不支持样本放宽核心断言。记录 WGC 评估输入。
- **签认**：执行人/日期、复核人/日期、已知边界、未覆盖/残留风险、最终结论。测试执行记录不等于验收批准；BLOCKED/INCONCLUSIVE 不得在汇总里写成通过。

---

## 十一、通过门槛与暂不覆盖

### 11.1 首批可交付门槛（依赖满足后整体评审）

1. L1 全部 PASS：CFG-01~03、CMD-01~06、PT-01~08、CL-01~10、MG-01~17、EX-01~09、SEC-02；SEC-01 在构建包含 subagent 时必须 PASS，未包含时以注册入口结构检查记录（subagent 落地后转为必跑）；全量 ctest 绿（含旧测试）及 `--version`。
2. L1-IMG IMG-01~09 全部 PASS：来源/硬拒绝/manifest/一次性/失效/回填真实贯通；未做前整体不得 PASS。
3. L2 核心：HT-01~13、HT-15 全部通过；HT-14 的确定性 OS 状态 provider 单测必须绿，实际锁屏仅可补证/环境BLOCKED；HT-16 需在合适权限环境执行或有记录的残余风险接受，不能默认 PASS；CMP 必做记录齐全。真实桌面 SKIP 需人工补测等价场景。
4. L3 E2E-01~12 全过（脚本驱动）。LIVE-01 在真实视觉模型上至少成功一次；若重试后仍 INCONCLUSIVE 或失败不得签整体 PASS（不能用 mock 代替真实看图冒烟）。
5. 无 P0/P1 缺陷：未经当次确认/未 Armed/同批绕过派发、错误背景/坐标目标、绕过 auto 或通用确认、日志/工作区截图泄露、一次性重发、helper/线程残留、死锁卡死、旧确认/旧观察/旧截图重用、虚假成功或报告。
6. 依赖未齐的任意阶段不得签「首批整体通过」；只能报告独立已执行层及 BLOCKED 明细。

### 11.2 不在本报告范围

系统 SendInput/全局急停热键（本稿 TUI 内 F12 急停不是 OS 全局键）、UIA 语义树/元素动作、拖动/粘贴/悬停、启动/激活/恢复、多平台、录屏/OCR；以及**不支持**的子代理继承、非交互无人值守、长期授权（只做负向 SEC/MG 用例，不提供正向能力）。后置项各自追加设计和测试，不沿用本报告绿。

---

## 十二、v1.0 → v1.1 复查处置索引

- 虚构 `EX-IMG-*`/`EX-GATE-*` 已消除：真实套件为 CFG/CMD/PT/CL/MG/EX/SEC/IMG/HT/E2E/LIVE/CMP，汇总范围与正文一致（§二、§10.2）。
- B1 同批绕过：新增 MG-07~10、IMG-05/06、E2E-07：Captured 不当 Armed；成功请求 manifest→下一响应批 Armed→动作/批次结束关闭；一次性不重发；旧图不 rearm。
- 急停：CMD-05、E2E-09 覆盖 busy 工具等待及 confirm-active 的 F12（唯一终端内急停键，不映射 CtrlX），直接 requestOff；ESC 只中断；/exit 有界 shutdown（CMD-06/E2E-10）。
- 风险分支/插件/隐私：EX-01/02/05/08 对齐设计 §5.1、§4.2；旧 auto/通用确认不放宽，text 不泄漏到 UI/log。
- IPC 取消冲突：PT-05/06、CL-03~07 覆盖独立 cancel 控制 id、ack/终态分离、先到终态、超时 late 吸收；不再把合法取消迟到当坏帧。
- 多模态合同：IMG-01~09 覆盖来源/硬拒绝/manifest/一次性/失效/预算/持久化；依赖未完成继续 BLOCKED，不再模糊写 fake 层替代。
- 复查第二轮再次修订：长期窗口 grant 改为**每次截图/每动作单独确认、只消费一次、无长期授权**（MG-04/05/06、E2E-04），同进程同 HWND 复用不再作为可检测 invalid 承诺，风险如实保留；新增 SEC-01/02 子代理/非交互隔离负例；同步 F12 唯一终端内急停、预算公式（CL-07）、transient captureTag/一次性 sidecar（IMG-04/05）、Armed 后刷新失败关闭旧观察（MG-07/IMG-03）、一次性发送与 E2E-07 故障注入区分（该轮“modifiers 去重接受”已由 2026-12-15 用户批准收窄 D5 取代：首批取消组合键，见 §12.1）。
- 返回语义：取消/部分/不确定表 MG-16/EX-07/HT-12/13；`CUA_PARTIAL` 已移除，改 status partial+原因码；`dispatched_unverified` 绝不显示 ✓；观察类无 dispatched。
- 其他：CFG-01~03、CMD-01~04 补配置/命令/clear/resume/model/vision/状态快照；HT-04/05/08/09/10/11/12/14 补阈值/清理/方向/消息/环境；真实模型随机性从确定性门槛移出，仅 LIVE-01 冒烟，E2E 用脚本化驱动。

### 12.1 批准前复核处置（2026-12-15）

按设计 §2.2 的可注入 `ICLFCuaBackend/Clock/Confirm/SessionProbe` 与纯 `CLFCuaBudget` 修正 CL-07：纯函数/宿主 FakeClock 精确断言预算与 hello 3s、截图 5s 边界；helper 的真实 OS 计时只由 HT 真实时钟宽容上界验证，不再声称父 FakeClock 控制 helper。HT-03 删除“纯黑 vs 全零”的不可判定 oracle，统一为合法纯黑保留、仅客观 API 失败判错；新增设计 §2.2 ICLFCuaTransport/FakeHelperTransport 与 `qa_CLFCuaHelperCore` seam（CL 头、HT-04、§九步骤 3 已引用）。**用户 2026-12-15 明确选择收窄 D5**：本机标准 Edit Ctrl+A 探针未生效；design/test 的 press_key 只支持白名单单键、schema 无 modifiers，传入即前置拒绝（MG-11/EX-03/EX-07/HT-09/CL-07）；组合键/快捷键后置另立设计，不提供 best-effort 组合键。CL-10 收窄为宿主 client，真实 helper 的 stderr 正文哨兵由 HT-08 检查；HT-01 增加 helper 依赖/IO 隔离；CMD-05 增补 Disabled/master=false 时 F12 不拦截；MG-09 覆盖 onTurnEnded 所有退出、MG-12 增补确认等待期间 list/token 轮换；IMG-04/06/07 增补失败不 spend、剥图 sticky、wrap-up、同代第二张 captureSeq 与跨门禁 spent；§二/§九改为按相位报告独立子集，不再把整组 CMD/MG/EX 宣称为多模态前可全跑；§10.2 补 CMP 记录行。总用例仍 93 项，全部未执行，无 PASS。
