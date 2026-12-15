# CUA C-low 独立底层自动化验证报告

- 日期：2026-12-15
- 分支/基线：`feat/cua-low`，最终 C-low 基线 `d97f457`（后续仅本报告门禁结论更新；未推送远端）
- 依据：已批准 `设计-CUA电脑自动操作.md` v1.1、`测试-CUA电脑自动操作.md` v1.1
- 范围：仅 C-low 独立底层（`clf_cua`、`clf_cua_helper_core`、`clf_cua_helper_win32`、`CLFCuaHelper.exe`、10 个 `qa_CLFCua*` target）。不含产品 Manager/gate/确认/六工具/TUI/真实模型验收。
- 结论：**C-low 独立底层出口门禁（PT-01~08、CL-01~10、HT 核心/helper 底层）已满足自动化通过，可进入 C-high；整体产品验收仍不签 PASS，不替代用户最终验收。**

## 〇、阶段门禁判定

- PT-01~08：全部 PASS（§三）。
- CL-01~10：全部 PASS/核心限定（§四）；FakeClock 超时/取消/tombstone/grace 全由注入时钟驱动，读线程/监视线程 join 无泄漏无死锁，真实 helper 关键异步路径已集成验证。
- HT 核心（helper 底层，设计 §九步骤2 "raw 消息坐标/顺序/方向/释放符合合同"）：真实窗口/截图/输入/取消/部分失败释放/清理/隐私/不扰民均已真实验证（§五）。
- 仍不签整体产品 PASS 的项（不阻断 C-high 开始实现，但阻断最终整体验收签认）：HT-11 的 Manager token/startTime 身份绑定与完整跨进程覆盖矩阵、HT-05 只读 ACL/并发活跃锁细分、HT-12/13 组合穷举、HT-14 Manager 锁屏 provider、HT-16 权限环境、CMP 代表应用记录、正式总报告签认；以及 C-high 的配置/命令/Manager/gate/工具/多模态接入/E2E/LIVE 全部未开始。

## 一、环境与基线命令

- Windows 10 Pro 10.0.26300（26H2），标准交互桌面；MSVC Visual Studio 18，CMake 多配置 Debug（`-C Debug`）。
- 构建：`cmake --build build --config Debug -j6` → exit 0
- 全量：`ctest --test-dir build -C Debug --output-on-failure -j6` → **58/58 passed，约 11.8s**
- 版本：`.\bin\Debug\CLFCode.exe --version` → `v0.10.1`，exit 0
- 产品代码未接线到 core/tui；`CLFEvents`/插件 ABI/共享核心文件语义未改。

## 二、CUA QA 目标当前实测（全部 exit 0）

| target | tests | asserts | 主要职责 |
|---|---:|---:|---|
| qa_CLFCuaProtocol | 8 | 109 | PT-01~08 协议/帧/白名单/hello/预算/终态/max响应 |
| qa_CLFCuaHelperCore | 4 | 38 | HT-04 缩放档位/4MiB/坐标映射纯函数 |
| qa_CLFCuaInputPlan | 6 | 86 | click/scroll/type/press 纯消息计划与严格边界 |
| qa_CLFCuaWin32Input | 4 | 40 | 真实 SendMessageTimeoutW 顺序/参数/取消旗标中途停发 |
| qa_CLFCuaWin32Capture | 6 | 86 | 真实 PrintWindow PNG/黑屏保留/cloaked/最小化/阶梯重编码 |
| qa_CLFCuaTempStorage | 4 | 111 | 私有目录/nonce/CREATE_NEW/owner marker/孤儿 GC/逐级 reparse 拒绝 |
| qa_CLFCuaWin32Windows | 8 | 96 | 真实枚举/过滤/cloaked/截断/100上限/格式/叶命中 |
| qa_CLFCuaHelperProcess | 1 | 42 | 真实 helper 匿名管道/异步 BUSY/隐私哨兵/stderr/临时目录清理 |
| qa_CLFCuaWin32Process | 23 | 293 | 真实父进程/Job/截图落盘/真实输入及取消/partial/释放重试/水平滚轮/HT-10不扰动 |
| qa_CLFCuaClient | 30 | 660 | 独立读线程/条件队列/FakeClock/FakeTransport/真实客户端集成 |
| **合计** | **94** | **1561** | 旧 target 均保持通过 |

另：`qa_CLFCuaClient` 自身连续独立重跑数十次通过；`qa_CLFCuaWin32Windows`、`qa_CLFCuaWin32Capture`、`qa_CLFCuaHelperProcess`、`qa_CLFCuaWin32Process` 各自多次重跑通过。

## 三、PT 矩阵（qa_CLFCuaProtocol + 客户端/真实入口）

| ID | 结果 | 证据摘要 |
|---|---|---|
| PT-01 | PASS | request/response/hello/cancel/shutdown 真实编码往返；中文 UTF-8；大 uint64 id；HWND 十六进制字符串。 |
| PT-02 | PASS | 空/2字节/半帧 NeedMore；零长/超 256KiB/坏 JSON 拒绝；不按声明长度预分配。 |
| PT-03 | PASS | 坏 UTF-8/JSON、缺字段、类型错、多余字段、非对象 → Error。 |
| PT-04 | PASS | 未知 method/eval/launch 拒绝；cancel 仅 target_id；错误对象白名单；helper 严格 schema 对未知字段/错类型零派发（见 HT-09）。 |
| PT-05 | PASS | pending 表：普通首终态 Delivered、重复 DuplicateActiveTerminal、UnknownId；tombstone 迟到只吸收计数不交付；客户端读线程对 unknown/duplicate/非响应帧 → CUA_PROTOCOL_ERROR Faulted。 |
| PT-06 | PASS | cancel 独立 id B/target A，ack 不结算 A；accepted true/false、already_settled、取消先/后到均由协议+客户端+真实 helper 验证。 |
| PT-07 | PASS | hello 版本/platform/route/methods/coordinate 严格校验；谎报→Faulted；真实 hello 精确白名单通过。 |
| PT-08 | PASS | 二分确认 256KiB payload 恰界成功/多1字节拒绝；中文+emoji UTF-8 往返；安全错误只带码/摘要，不回显正文。 |

## 四、CL 矩阵（qa_CLFCuaClient；FakeClock/FakeHelperTransport + 真实集成）

| ID | 结果 | 证据摘要 |
|---|---|---|
| CL-01 | PASS | Fake hello→Ready/版本/锁屏；顺序 list/screenshot/输入错误 id 配对；真实默认工厂 hello/list/错误映射/优雅 shutdown；真实截图+输入由 Win32Process 旧原语及新 client 集成覆盖。 |
| CL-02 | PASS | 工厂启动失败/hello 谎报/hello error/hello 3000ms 超时→Faulted、终止、不自动重启、generation/id 规则。 |
| CL-03 | PASS | A 在途第二普通请求本地 CUA_BUSY、不写帧不耗 id；cancel B 新 id/target A 独立 ack；A 结算后 C 才可发。 |
| CL-04 | PASS | cancel 生效：partial/CANCELLED dispatched=true/uncertain=true/sent_units；cancelled 未发 dispatched=false/uncertain=false；ack 先/后到均不代替 A 终态。 |
| CL-05 | PASS | A 正常终态先到→cancel ack accepted:false already_settled；ack accepted先到但A正常完成先返回→正常终态胜出；后续 id 正常。 |
| CL-06 | PASS | FakeClock 动作超时→本地 CUA_TIMEOUT/uncertain/dispatched=null/cancel已发；grace 内迟到成功只吸收计数，不改成功/不重派/不回调；释放后新请求可发；advance 超过 grace 不误杀。 |
| CL-07 | PASS | 纯预算公式；hello 2999/3000/3001；screenshot 4999成功/9999恰点/超1ms；输入 parentWait 2500/2750；grace 2000 恰点；外部 cancel 无 ack 无终态强杀并同时唤醒 execute/cancel 挂起者；ack 已到终态不到仍强杀；目标终态先到 ack 缺失不误杀。全部 FakeClock 驱动，无墙钟睡眠。 |
| CL-08 | PASS | EOF/半帧/协议违规→等待者唤醒为 uncertain/HELPER_CRASHED 或 CUA_PROTOCOL_ERROR/Faulted；重复终态/未知 id/非响应帧协议错；首到合法终态只交付一次；真实外部 TerminateProcess helper→在读 execute 得 HELPER_CRASHED/Faulted；线程可 join。 |
| CL-09 | PASS(核心) | 正常 ack→EOF→Stopped、可再 start 新 generation/id 从1；在途先 cancel 等终态/grace→shutdown；ack 超时/退出超时 Job 强杀 Faulted；真实 helper 在途 shutdown→partial CANCELLED→Stopped；新 Win32Transport 析构 Job close 杀未 shutdown helper。未另建独立父进程被强杀 harness（由 Job KILL_ON_JOB_CLOSE + 句柄关闭等价语义覆盖）。 |
| CL-10 | PASS(宿主client) | 同目录 executableDir helper；PEB 命令行=该绝对路径无参数；HANDLE_LIST：额外 inheritable Event 未在 helper 继承（DuplicateHandle+CompareObjectHandles，另有可复制子句柄非空洞护栏）；每 id 一终态/ack/迟到吸收。dumpbin：helper 仅依赖 USER32/gdiplus/dwmapi/bcrypt/KERNEL32/GDI32/ole32/CRT，未导入 ws2_32/winhttp/wininet/mswsock 等，未见 socket/listen/bind/accept 导入；无监听端口实现。 |

## 五、HT 核心覆盖（真实桌面夹具/真实 helper）

| ID | 当前状态 | 证据/剩余 |
|---|---|---|
| HT-01 | PASS(核心) | 真实 hello 精确能力/版本/route/coords；helper PMv2（外部 GetDpiAwarenessContextForProcess+Are...==-4）；真实 PrintWindow/PNG；真实同步 click/type/press；依赖导入仅系统/CRT（见上）。无源码/配置/工作区读取路径；helper 仅协议、窗口消息、私有临时目录。 |
| HT-02 | PASS(核心) | 真实可见窗入列；隐藏/零客户区/真实 DWM cloaked(Set13/Get14)/5类系统外壳类过滤；标题230→200码点(代理对不拆)；105窗→100条且Z序保留最新；返回 environment 与 window_id/pid/title/app/client_width/client_height/minimized；无裸 HWND/base64。 |
| HT-03 | PASS(核心) | 真实客户区正确颜色/尺寸；系统GDI+可解码；纯黑RGBA(255,0,0,0)照常成功；无效/最小化/真实cloaked明确失败不返假图；1920/4MiB阶梯重编码真实高熵窗。 |
| HT-04 | PASS | 纯函数缩放/4MiB恰界/候选档去重/floor坐标边界，真实大窗与高熵窗元数据一致。 |
| HT-05 | PASS(核心) | safe leaf 拒绝 `..`/分隔符/冒号/通配/控制/超长；BCrypt nonce 32hex；私有 `<pid>-<nonce>` 目录必须不存在且非重解析；owner marker；writeNewFile CREATE_NEW 不覆盖/分块/失败删半成品；cleanupDirectory 不递归/不跟重解析；cleanupOrphans 仅 marker 精确+原PID已退出；真实 helper 退出后无本PID残留；启动 GC 清被强杀前代目录。新增真实 junction 攻击：baseRoot 自身为 junction，或 baseRoot 的中间组件为 junction（alias\\cua 尾部不存在），`createPrivateDir`/`writeNewFile`/`cleanupDirectory`/`cleanupOrphans` 均逐级验证拒绝（ERROR_CANT_ACCESS_FILE/失败 removedCount0），不在 target 创建 `<pid>-<nonce>`/escape 文件；同目录树正常非重解析 baseRoot 仍可创建/写入/清理。`pathIsSafeDirectory` 以 GetFullPathNameW 逐级 GetFileAttributes 检查每级真实目录且无 FILE_ATTRIBUTE_REPARSE_POINT：创建前允许缺失尾部，创建后要求全存在。未逐项构造只读 ACL/并发活跃锁矩阵（残余，整体 HT 验收继续补）。 |
| HT-06 | PASS(核心) | 真实 left 单/双、right、middle 原始消息顺序/wParam/lParam/叶偏移/叶实际收到；纯计划边界/拒绝。 |
| HT-07 | PASS(核心) | 纯函数 x/y ±、zDelta方向倍率、屏幕坐标/越界拒绝；真实 helper 垂直 wheel zDelta=240 与水平 WM_MOUSEHWHEEL x正→zDelta=-120、lParam屏幕点均被夹具收到。 |
| HT-08 | PASS(核心) | 纯计划 ASCII/中文/空格标点/2048上限/2049/空/控制/孤立代理/emoji/坏UTF8；真实 helper type_text 中文+ASCII逐码元到达；真实哨兵 S3cr3t-秘密-Z9 实际目标严格一致/sent_units=12；错误不回显正文、stderr 0；独立 stderr 不混 stdout。 |
| HT-09 | PASS(核心) | 纯 press_key 白名单/扩展 bit24/down→up/非法零事件；真实 Delete down/up；helper 严格 schema 对 modifiers/未知字段 CUA_INPUT_UNSUPPORTED 零 KEYDOWN，错类型 CUA_INVALID_PARAMS 不崩。 |
| HT-10 | PASS(核心) | 真实 helper 同一场景连续执行 TypeText、Click(left double/right/middle)、PressKey、Scroll(y/x) 全部真实输入类；动作前基线 `GetForegroundWindow()`、`GetCursorPos()`、`GetClipboardSequenceNumber()` 与全部动作后严格相等（前台HWND/真实指针坐标/剪贴板序号零变化）。hello routes 已由 handshake validateHelloResult 精确校验 window_messages；无系统输入参数路径（代码只 SendMessageTimeoutW，不调用 SendInput/剪贴板 API）。未在真实多窗口焦点切换竞态下重复。 |
| HT-11 | 未完成 | 错 PID/startTime/销毁/HWND 重用/同名/覆盖其他进程顶层身份矩阵未做；当前 helper 仅 IsWindow/后代命中；高层 token 身份预计 C-high Manager。 |
| HT-12 | PASS(核心) | 真实部分 type 第2字符超时、click UP超时、press_key UP超时及 KeyUp重试、right/middle UP重试、double 第三事件超时只重试最后UP、scroll单事件超时/首事件DOWN超时 uncertain/dispatched语义，均有真实消息计数。非全部组合穷举。 |
| HT-13 | PASS(核心) | 真实在途 cancel type_text/click/scroll/press_key 覆盖 accepted:true→partial CANCELLED/释放/正常先完成胜出/同helper复用/新client真实cancel；FakeClock grace/wake及真实shutdown-in-flight。 |
| HT-14 | 不属 C-low 完成 | 锁屏/会话不可用注入 provider 与 Manager gate；真实锁屏不测。 |
| HT-15 | PASS(核心) | 正常 shutdown ack/EOF/exit0；显式 terminate 幂等；grace用尽/退出超时/ack超时 Job强杀；helper崩溃/外部强杀 EOF唤醒；真实客户端析构 Job KILL_ON_JOB_CLOSE；退出临时目录/PID目录零残留；重启新generation/id/新目录。 |
| HT-16 | 未执行 | 权限/UIPI/提权夹具需权限环境或风险接受，属整体验收，不在 C-low 自动化签认。 |

## 六、本轮已发现并修复的根因（C-low 代码）

1. **deadline 锚点竞态**：超时 deadline 曾在 writeFrame 返回后算，FakeClock 可在通知写出与计算间推进导致预算顺延、join 挂起；现 execute/shutdown 在初始锁内、写出前锚定绝对 deadline。
2. **helper 未设 PMv2**：按设计补齐；旧 Win32Process 夹具改为同 awareness，非96 DPI 坐标漂移回归消除。读取属性是 `DWMWA_CLOAKED(14)`，写入才是 `DWMWA_CLOAK(13)`。
3. **helper schema 宽松**：`modifiers`/未知字段被忽略并真实输入；count/button/delta 错类型 nlohmann 抛异常杀进程；screenshot 安全检查晚于采集。已严格白名单/安全整数读取/`CUA_INPUT_UNSUPPORTED`零投递/提前 safe-leaf；测试真实验证。
4. **list_windows 缺约束**：补系统外壳过滤/零客户区/标题≤200码点/≤100条 Z序/app+尺寸+minimized/environment。
5. **继承白名单测试空洞风险**：Object 指针本机为0不可用；改用子句柄数值枚举+任意真实子句柄复制成功护栏+同值 sentinel 复制/CompareObjectHandles，避免错误码漂移误报。

## 七、仍不签整体 PASS 的剩余项（下一步）

- HT-11 身份/错窗口/其他进程顶层覆盖矩阵（含 Manager token/startTime 归 C-high）。
- HT-05 更完整 ACL/并发活跃锁矩阵；HT-12/13 组合穷举与更多目标慢响应阶段。
- HT-14 会话锁定 provider（Manager/C-high）；HT-16 权限环境/风险接受。
- CMP 代表应用兼容性记录（自建 Win32 夹具已全过；系统文本/Chromium/WPF 等按环境记录）。
- 正式总测试报告回填/签认；C-high 共享接线尚未开始。
