# 进度

> 跨会话、跨机器的接手点。阶段变化时更新这里，不要依赖对话记忆。
> 同步自 `.claude/progress.md`（2026-12-11，HEAD `8a4b9d2`）；历史明细以原文件为准。2026-12-15 批准/G0 记录在本文件更新。

## 当前阶段

- 主题：多模态图片输入（先行）、CUA 电脑自动操作（产品功能）、subagent（后置）、UI 界面信息显示优化（长期）。
- 阶段：**M 批次已完成并获用户签认（2026-12-15）**；`feat/multimodal` 已合入 master（`cad1ef4`）。**C-low 进行中**：分支 `feat/cua-low` 已完成协议/预算、HelperCore、Client pending/tombstone、纯输入规划、真实 Win32 有界投递、真实 PrintWindow 截图+GDI+ PNG 编码/1920与4MiB阶梯重编码、私有临时目录/安全落盘/不递归清理、owner marker/保守孤儿 GC，以及 **DWM cloaked 拒绝 + EnumWindows 顶层窗口枚举/HWND 十六进制转换**；全量 56/56 通过。C-low 后续：叶窗口解析、取消释放、可运行 Helper.exe、管道/Job/读线程/FakeClock/Transport；C-high 仍等 C-low 通过。尚未推送远端（用户明确本地提交暂不推送）。
- 状态：多模态设计 **已批准 v2.4**。M1：类型/配置/`CLFImageInput`；M2：read_file 图片分支、executor 注入/抽取/门禁/软降落/事件/Context 存储、AgentLoop 视觉判定+atomic 开关。**M3a**：manifest 类型/协议 body+manifest（user图数组、tool段末聚合、失败文字块）、W1 1024/图、buildRequestBody 历史→窗口→encoded→adapter、sync 剥图 sticky 重试。**M3b（本轮）**：`ICLFImageDeliveryObserver{onImagesDelivered(manifest,responseId), onResponseFinished(id), onTurnEnded(reason)}`（后续 CUA Manager 实现/注册，非拥有）；AgentLoop 每条完整合法响应进程内单调 `responseId`（不复用），仅接受响应交付、HTTP 错/中断不交付；`onResponseFinished` 在工具批结束/无工具早退后调用；RAII `onTurnEnded(reason)` 覆盖 normal/error/interrupt/exception/concluded/wrapup 全部退出；内存 `m_deliveredCuaCaptures{gen,seq}` sidecar 成功交付即记，`buildRequestBody` 对已 spent/零 tag CUA 图改文字占位不重发（wrapUp 全部 CUA 占位；普通 read_file 不受影响）。**尚未做 M4**：`m_images` 沿 ToolFinished 落库/turn/event_log/重放、适配器图片占位、`/vision` 命令、配置文档/模板/CHANGELOG、实机 V1-V7；CUA 真 `onImagesDelivered` Manager 实现仍待 C-high。测试补强（本轮）：wrapUp CUA占位+read_file保留+不二次交付、/vision off→on 后 spent 仍占位均有集成断言；sync 剥图实测，流式共享 httpErrorResult 但未单独 e2e；S1-S10/IMG 尚未逐条一一对应；CUA/subagent/UI 功能测试未执行，CUA 报告空白。
- 更新：2026-12-15。
- M3 最终实测（2026-12-15，Debug）：`ctest --test-dir build -C Debug --output-on-failure -j6` **47/47 passed**，Total Test time 11.73s；`--version` v0.10.1 exit0。qa_CLFAgentLoop 新增：Fake observer 验证 CUA tag 交付→onImagesDelivered(responseId1)→onResponseFinished(1)→Normal；第二次同 tag（中间 /vision off→on）只占位无 image_url 且不重复交付，responseId2/finish2；HTTP 400 致命错误无交付、无 finished、onTurnEnded(Error)；wrap-up 仅 CUA 占位、普通 read_file 仍发送、无第二次交付、onTurnEnded(WrapUp)。M3a 记录 47/47 11.79s、M3b 11.80s、M2 11.73s、M1 12.17s。
- **M4 本轮实现**：`CLFMessageCodec` 增 images 四字段序列化/解析（messagesToJson/FromJson、`imagesToJson/imagesFromJson`；`serializeEventLog` 可选 images）；`CLFSessionWriter` 把 `ToolFinished.m_images` 写入 turn tool 消息与 event_log；`CLFSessionReplayer` 从 event_log（新文件权威）或 turn 行（老文件兜底）恢复 HistoryToolTrace.m_images，tag 恒零。`CLFTerminalEventAdapter` ToolFinished 与 HistoryToolTrace 渲染 `   ⎿ 图片: path (size)` 占位（不输出 base64/tag）。新增 `/vision [on|off]` 命令（状态/模型视觉能力/vision_models/会话开关/配置默认/历史轮数；on 对不支持模型仍开启并提示软跳过；off；非法参数不改状态）。`config/README.md` 三键说明+示例、`config/agent_settings.json` 模板三键、`CHANGELOG.md` 未发布新增段落。新增 `qa_CLFImagePersistence`（C1/C2/C3/R1/R3）与 terminal adapter E1/E2、dispatcher M10 测试。
- 自动化基线（2026-12-15，Debug）：`cmake --build build --config Debug -j6` exit0；`ctest --test-dir build -C Debug --output-on-failure -j6` **48/48 passed**，Total Test time 11.90s（新增 target qa_CLFImagePersistence）；`--version` v0.10.1 exit0。
- **真实 V1–V7 实机验收（2026-12-15，执行结论 PASS，用户已签认）**：使用用户提供 `config/agent_settings.local.json` 真实 key/模型 deepseek-flash 与专用工作区 `testCLFCode`，CUA 驱动真实 Windows Terminal 的 `v0.10.1` 交互 TUI；逐检查点截图+会话 jsonl。证据包：`E:\wjh_work\Project\ProjectClion\testCLFCode\multimodal_test\results\acceptance-20261215-124125\`（`ACCEPTANCE-REPORT-V1-V7.md`、`structured-turn-summary.json`、`SHA256SUMS.txt`、截图/会话）。结论：V1 首屏/开关；V2 真图答出 v0.10.0/HTTP415/CLFServer 且 event_log images=1；V3 /vision off 无 images+跳过文本；V4 /model deepseek-v4-pro 能力不支持+软跳过无 images；V5 dsh 图后两轮无工具答出 HARNESS、qq回复加语音（图内独有）；V6 resume 历史占位、默认回落 off、文本续聊正常、重新 /vision on 后无工具答出仅图内可见“你是谁”；V7 纯文本正常且会话无 images。共10个新真实 assistant turn。V3 模型附带错误自述已记录为模型元叙述异常、不影响结构化证据与判定。真实 key 仅存在临时配置，已删除含 key 副本并保留 redacted 快照；未改仓库 local 配置/未修改照片内容。**用户于 2026-12-15 明确确认签字，M 批次完成**；M11/CUA 真链仍未执行。
- 工作区：master 已含 M 全部提交到 `cad1ef4`（含实机签认记录）；当前分支 `feat/cua-low`（从 master 建）。C-low 首个切片只新增 `src/CLFComputerUse/CLFCuaTypes.hpp`、`CLFCuaProtocol.hpp/.cpp`、`src/test/qa_CLFCuaProtocol.cpp`，并在 `src/CMakeLists.txt`/`src/test/CMakeLists.txt` 仅追加新库 `clf_cua` 与新测试注册（未接 core/tui、未改共享源码行为）。实机验收原始证据在 `testCLFCode/...` 不入库；远端尚未推送。活跃计划在 `.dsh/plans/`，`.claude/plans/` 与 archive 未改。
- C-low 首个切片实测（2026-12-15，Debug）：构建 exit0；`ctest --test-dir build -C Debug --output-on-failure -j6` **49/49 passed**，Total Test time 11.70s；`--version` v0.10.1 exit0。`qa_CLFCuaProtocol` 覆盖：PT-01 request/response/error/cancel/shutdown 帧往返+中文 UTF8+uint64 id；PT-02 NeedMore/截断/零长/超 256KiB（不预分配）；PT-03 坏 JSON/UTF8/缺字段/类型错/多余字段；PT-04 未知 method/cancel 参数/encode 白名单；PT-06 cancel target_id 编码；PT-07 hello 严格字段/版本/平台/route/方法集合/坐标空间；预算纯函数 Te250/R1500/parent500/grace2000/hello3s/screenshot5s/click2或4/pressKey2/type_text上限2048。尚未实现：PT-05 pending/tombstone 状态机、PT-08 最大响应/隐私约束完整矩阵、CL/HT/HelperCore/Helper/client。C-low 未完成，不得宣称通过。
- C-low HelperCore 切片（2026-12-15，feat/cua-low）：新增 `src/CLFCuaHelper/CLFCuaHelperCore.hpp/.cpp`、静态库 `clf_cua_helper_core`、`qa_CLFCuaHelperCore`（新目录；仅 cmake 注册 targets）。纯函数：`fitToLongEdge` 不放大/等比向下取整/至少1/非法返回0；`captureEncodeLadder` 首档≤1920，若 PNG 仍>4MiB 依次 1536/1280/1024（去重、小图不放大）；`withinPngBudget` 恰4MiB允许、+1拒绝；`mapScreenshotPoint` floor(x*client/shot)且仅截图内点/正尺寸返回。**实测构建 exit0、`qa_CLFCuaProtocol` 与 `qa_CLFCuaHelperCore` 目标通过、全量 50/50 passed 11.83s、`--version` v0.10.1 exit0**。尚未实现真实 PNG 编码/PrintWindow/helper.exe、CL 状态机、探针；C-low 未完成。
- C-low Client 状态机纯逻辑切片（2026-12-15，feat/cua-low）：新增 `CLFComputerUse/CLFCuaClient.hpp/.cpp`（加入 clf_cua）与 `qa_CLFCuaClient`。仅实现与传输无关的 `CLFCuaPendingTable`：`allocateId` 单调唯一、openOrdinary/openCancel、首终态 Delivered/CancelAck、活动 id 重复终态→DuplicateActiveTerminal、未知 id→UnknownId、超时→Tombstone 后迟到终态只吸收计数且不回调成功；cancel 用独立 id/target，ack 不结算目标 A，目标非法/已结算拒绝。**实测构建 exit0、3 个 CUA target 通过、全量 51/51 passed 11.77s、`--version` v0.10.1 exit0**。注意：真实管道/Job/读线程/真实时钟/ICLFCuaTransport/FakeClock/FakeHelperTransport、CL 完整超时取消竞争、PT-05 协议入口整合均尚未实现；C-low 未完成。
- C-low Helper 输入纯规划切片（2026-12-15，feat/cua-low）：新增 `src/CLFCuaHelper/CLFCuaInputPlan.hpp/.cpp`（加入 clf_cua_helper_core）与 `qa_CLFCuaInputPlan`。仅纯消息规划不调 Win32：click left/right/middle 单次 down/up、仅 left 双击 DOWN/UP/DBLCLK/UP（wParam MK_*、up=0、lParam=MAKELPARAM(x,y)、坐标0..65535）；type_text 严格 UTF-8→UTF-16 仅 BMP 可打印，控制/孤立代理/非法 UTF8/emoji非BMP/空串/超2048 前置拒绝且零消息，逐 code unit WM_CHAR。**实测构建 exit0、4 个 CUA target 全过、全量 52/52 passed 11.71s、`--version` v0.10.1 exit0**。press_key/scroll、叶窗口坐标、SendMessageTimeoutW 真实投递、PNG/PrintWindow/helper.exe 等仍未实现；C-low 未完成。
- C-low InputPlan 补全（2026-12-15）：`planPressKey` 单键白名单（A-Z/0-9、Enter/Escape/Tab/Backspace/Space、四方向/Home/End/PageUp/PageDown/Insert/Delete 扩展键、F1-F12），固定 down→up 两事件、lParam extended bit24/up previous+transition，拒绝 f1/Ctrl+A/F0/F13/空名等；`planScroll` 恰一轴非零，垂直 zDelta=120*deltaY、水平=-120*deltaX、wParam 高字有符号16位、lParam 屏幕坐标支持负16位，零/双轴/超 int16/越界拒绝零消息。仍纯规划，**未调用 Win32/未投递**。实测 52/52 passed 11.72s、构建 exit0、version v0.10.1。
- **C-low 真实 Win32 输入原语（2026-12-15，feat/cua-low，本地提交）**：新增 `src/CLFCuaHelper/CLFCuaWin32Input.hpp/.cpp`、静态库 `clf_cua_helper_win32`（clf_cua_helper_core + user32）与 `qa_CLFCuaWin32Input`。`sendInputMessagesBounded(HWND, messages, timeout=250ms, cancel*)` 逐条只用同步 `SendMessageTimeoutW(SMTO_ABORTIFHUNG|SMTO_BLOCK)`，无 PostMessage/SendInput；非法 HWND→ERROR_INVALID_WINDOW_HANDLE，取消旗标零投递→ERROR_CANCELLED，失败/取消立即停发不自行清理。**真实 Win32 自建隐藏窗口夹具**（非 mock）记录并断言：left 双击4条消息顺序/wParam/lParam=MAKELPARAM(7,9)；type_text "Hi你"3条 WM_CHAR；press_key Delete VK_DELETE down/up+extended bit；scroll WM_MOUSEWHEEL zDelta+240/lParam(-5,40)。**真实内置 EDIT 子控件**收到同步 WM_CHAR 后 GetWindowTextW 确为 L"Hi你"（35 asserts/3 tests passed，0.03s）。全量 **53/53 passed 11.77s**、构建 exit0、`--version` v0.10.1 exit0。尚未实现叶窗口解析/真实 cleanup 放键、PrintWindow/PNG、可运行 Helper.exe、Transport；**仅低层原语真实验证，不宣称 C-low 或真实桌面验收通过**。
- **C-low 真实 Win32 截图/PNG 原语（2026-12-15，feat/cua-low，本地提交）**：新增 `src/CLFCuaHelper/CLFCuaWin32Capture.hpp/.cpp`（加入 clf_cua_helper_win32，链接系统 gdiplus）与 `qa_CLFCuaWin32Capture`。`captureClientPng(HWND)`：仅 GetClientRect 客户区；IsIconic 最小化→Minimized；无效窗口/零客户区/PrintWindow失败明确失败且不返假图；CreateDIBSection 32bpp top-down + PrintWindow(PW_CLIENTONLY|PW_RENDERFULLCONTENT)，alpha置FF，GDI+ 系统 PNG encoder 到内存 IStream；原始 PNG>4MiB→TooLarge（未做降采样重编码）；无全零/低熵启发式。**真实自建可见着色 Win32窗口**（WM_PAINT 填充 RGB(12,34,56)）：PNG签名/IHDR宽高等于实际客户区/系统 GDI+ Bitmap 解码成功/宽高一致/中心像素 RGBA=(255,12,34,56)。无效 HWND 与最小化客观失败断言；**26 asserts/2 tests passed 约0.30s，独立重复3次 exit0**。全量 **54/54 passed 11.75s**、构建 exit0、`--version` v0.10.1 exit0。尚未实现 DWM cloaked 判定、源长边>1920缩放、>4MiB阶梯重编码、临时目录/落盘/清理、可运行 Helper.exe；**仅截图/编码原语验证，不宣称完整 C-low/真实应用验收通过**。
- **C-low 截图为完整编码预算闭环（2026-12-15，feat/cua-low，本地提交）**：`CLFCuaWin32Capture` 新增 `captureClientPngBounded(HWND)`：源图长边>1920先缩至 captureEncodeLadder[0]（1920档等比向下取整、不放大）；若 PNG>4MiB 依次用 GDI+ HighQualityBicubic 重编码到 1536/1280/1024 候选，直至≤4MiB，全超→TooLarge；返回 m_sourceWidth/Height、最终 m_width/Height、m_scaled。QA 新增2 tests：大纯色窗口(源>1920) → m_scaled,dims=fitToLongEdge(...,1920)，PNG IHDR=最终尺寸，GDI+解码中心像素RGBA仍(255,12,34,56)；**真实1800×~1000高熵随机像素窗口** → `captureClientPng` 原始PNG实测>4MiB→TooLarge；`captureClientPngBounded` 实测缩至阶梯上的1024..1536档、PNG≤4MiB、IHDR/解码尺寸一致、alpha255。`qa_CLFCuaWin32Capture` **65 asserts/4 tests passed 约1.34s**，独立重复2次 exit0。全量 **54/54 passed 11.65s**、构建 exit0、`--version` v0.10.1 exit0。**仍未实现 DWM cloaked 判定、临时私有目录落盘/清理、完整 Helper.exe、Transport**；不宣称完整 C-low 或真实应用验收通过。
- **C-low 私有临时存储切片（2026-12-15，feat/cua-low，本地提交）**：新增 `src/CLFCuaHelper/CLFCuaTempStorage.hpp/.cpp`（加入 clf_cua_helper_win32，链接 bcrypt）与 `qa_CLFCuaTempStorage`。`isSafeLeafName` 仅单叶子≤128，拒绝 . .. 分隔符/冒号/通配/控制字符；`generateNonce` BCryptGenRandom 16字节→32hex；`defaultRoot` `%LOCALAPPDATA%\CLFCode\cua`；`createPrivateDir(baseRoot,pid,nonce)` 创建 `<pid>-<nonce>` 必须不存在并校验最终目录非 reparse；`writeNewFile(privateDir,leaf,bytes)` 仅绝对已存在非reparse目录+CREATE_NEW+|OPEN_REPARSE_POINT，分块写入/flush，失败删半成品不覆盖；`cleanupDirectory` 只删除该目录直属普通文件（跳过子目录/reparse 不递归）后 RemoveDirectory，失败报告 lastError。**真实文件系统 QA**：路径/通配/冒号拒绝、nonce 随机32hex、真实目录命名、重复目录 ERROR_ALREADY_EXISTS、写 PNG 字节读回一致、二次写 ERROR_FILE_EXISTS 内容不变、非法相对路径 ERROR_INVALID_PARAMETER、存在子目录时清理返回 ERROR_DIR_NOT_EMPTY 且保留子目录但直属文件已删，移除子目录后再清理成功，75 asserts/2 tests passed 约0.04s。首次失败为测试自身仍持读句柄/char比较，已修为读后关闭并 unsigned 比较；遗留测试临时目录已清理。全量 **55/55 passed 11.76s**、构建 exit0、`--version` v0.10.1 exit0。**未做旧进程目录 GC/owner marker/活跃锁、完整规范前缀矩阵、父指定文件名路径验证、helper 接线**；不宣称完整 C-low 或真实应用验收通过。
- **C-low owner marker + 孤儿 GC（2026-12-15，feat/cua-low，本地提交）**：`createPrivateDir` 创建目录后写入 `.clf-cua-owner`（`CLFCode-CUA-1\n<pid>\n<nonce>\n`），失败移除空目录。`cleanupOrphans(baseRoot,currentPid,removedCount)` 只扫直属非reparse目录：目录名 pid-nonce 格式、PID≠currentPid、OpenProcess 仅明确 ERROR_INVALID_PARAMETER 或 WaitForSingleObject 显示已退出；marker 用 OPEN_REPARSE_POINT 读且内容与目录严格匹配才调用不递归 cleanupDirectory。当前/存活/ACCESS_DENIED/无marker/错marker/子目录/reparse 均保留。**真实文件系统 QA**新增：伪造已退出 PID 的带 marker 目录被清理且 deletedCount=1；当前进程同名目录、无 marker 的 precious.txt、错 marker 的 precious.txt 均保留，随后手工清理当前目录；无临时目录遗留。`qa_CLFCuaTempStorage` **86 asserts/3 tests passed 约0.04s**；全量 **55/55 passed 11.84s**、构建 exit0、`--version` v0.10.1 exit0。未做活跃文件锁、全路径前缀/逐级重解析完整矩阵、helper 接线；不宣称完整 C-low。
- **C-low DWM cloaked + 窗口枚举（2026-12-15，feat/cua-low，本地提交）**：`clf_cua_helper_win32` 链接 dwmapi；`captureClientPng`/`captureClientPngBounded` 在 IsIconic 后查 `DwmGetWindowAttribute(DWMWA_CLOAKED)`，cloaked≠0→新状态 `Cloaked` 失败不返假图（查询失败不凭猜测拒绝）；现有真实着色/高熵窗口回归全过。新增 `src/CLFCuaHelper/CLFCuaWin32Windows.hpp/.cpp` + `qa_CLFCuaWin32Windows`：`listTopLevelWindows` 真实 EnumWindows 筛选可见/非最小化/非 cloaked/有标题，返回 hwnd/pid/title；`formatWindowId` 0x大写hex，`parseWindowId` 严格 0x+hex 非零，64位大值往返不丢精度。**真实自建可见顶层窗口**被枚举且 pid/title 正确；格式/非法输入断言；该 QA 通过（约0.12s）。全量 **56/56 passed 11.85s**、构建 exit0、`--version` v0.10.1 exit0。尚未用实际 cloaked 窗口做正向触发测试（仅代码路径与正常不误拒回归）；未做叶窗口定位/Helper.exe/Transport；不宣称完整 C-low。

## 新会话接手清单（先做）

1. 读本文件、`.dsh/plans/README.md`，再 `git status --short` / `git log -1 --oneline`。批准已落库，不需重新请示批准；若工作区有别人改动先核对，不 `reset/clean`。
2. **下一步：C-low**（CUA 独立底层，见 `分析/设计/测试-CUA电脑自动操作.md` v1.1）：只新增 `src/CLFComputerUse/`、`src/CLFCuaHelper/` 及对应测试/target；禁止改共享文件。在独立分支 `feat/cua-low` 从已合入的 master 开工；C-high 要等 C-low 通过并交接共享文件权。
3. M 已签认完成：自动 48/48、真实 V1–V7 PASS（证据见上）。已知注意：V3 模型错误自述见报告；流式剥图无单独 e2e；CUA `computer_*`/M11 尚未实现，属后续 C-high/S。
4. 按“实施排期”选**最早未完成且门禁满足**的批次。C-low 可与 M 并行但仅限新目录/新 target、不碰共享文件；C-high 等同步点 S1；B 仍缺计划，S1 前必须补。
5. 长期 UI 专题：分析/设计 v1.2/测试 v1.0 **均已批准**；仍不插队主序，实现放阶段边界，不得因 UI 自行改变当前主序或提前与 CUA/S 并行改 TUI/共享事件。

## 实施排期（2026-12-15 拟定）

> 按依赖与门禁排期，不承诺日历日期/工时。**建议主序：G0 → M → C-high → S0 → B → S1-S9**；`C-low` 可与 `M` 并行。阶段边界可经用户决定调序，但任何时刻不得两个执行者同时改同一共享文件。长期 `UI-L` 不插队本主序，详见下方“长期专题”。

### 总览

| 顺序 | 批次 | 前置门禁/同步点 | 并行属性 | 当前 |
|---|---|---|---|---|
| G0 | 批准与基线冻结 | 用户授权复核；修订并批准草案；更新状态；基线构建/测试 | — | **已完成 2026-12-15**（构建 exit0；ctest 46/46；--version v0.10.1） |
| M | 多模态底座 + v2.4 §4.11 产品 CUA 截图合同 | 多模态 v2.4 已批准；M1–M4 已完成并实机验收 | 关键路径，优先串行；只与 C-low 可并行 | **已完成并签认（自动化48/48；V1–V7 PASS）** |
| C-low | CUA 独立底层：探针/协议/helper/client | CUA 设计+测试 v1.1 已批准；新目录/新 target | C-high 的前置；M 已合入 master | **进行中：协议/预算/HelperCore/Client状态/输入规划 + 真实Win32投递/截图+缩放阶梯 + 临时存储/GC + DWM cloak拒绝/窗口枚举自建夹具通过（56/56）；叶窗口/Helper.exe/Transport待做** |
| C-high | CUA Manager/gate/工具/TUI + 真实截图接入 + 验收 | **同步点 S1**：M 完成且 C-low 通过；共享文件权交给 CUA | 与 M 只通过 C-low 并行；C-high 阶段不再让 M/S 改共享 | 未开始 |
| S0 | subagent 回合终态与结构化结果（不依赖异步底座） | 建议 C-high 完成后；subagent 测试 v1.2 已批准；G0 | 与 C-high 都会改 AgentLoop/TUI，**禁止并行** | 未开始 |
| B | 共享异步任务底座 + 后台 shell | **当前缺已批准活跃计划，须先补 B0 计划**；建议在 S0 后实现 | 文档调研可与 C-high 并行；改共享代码不得与 S0/C-high 同时 | 未开始；**前置缺失** |
| S1-S9 | subagent 主体、唤醒/持久化/命令/验收 | B1 完成（S1 起才可开工）+ S0 完成 + 测试 v1.2 批准 | 串行推进；S2 起按设计步骤 | 未开始 |
| UI-L | 长期 UI 信息显示优化 | 分析/设计 v1.2/测试 v1.0 均已批准；实现放阶段边界，不阻断当前 M/C/S | 长期线；不能与 CUA/S 同时改 TUI/共享事件 | 已批准，未实现；不插队 |

### G0：批准与基线 — ✅ 已完成（2026-12-15）

- 用户授权「复核，没问题则批准，提交推送，然后准备开工」。五条独立复核线（CUA 设计、CUA 测试、多模态、UI 测试、subagent 测试）发现的问题已全部回写草案并复审 APPROVE-READY：多模态 v2.4（responseId/onTurnEnded/captureSeq/来源身份绑定/sticky 重试/wrap-up/S1-S10）、CUA v1.1（隐私顺序与显示分支、身份生命周期、测试 seam/FakeHelperTransport/HelperCore、纯黑截图不再像素启发式、组合键经用户批准收窄 D5）、UI 测试 v1.0（outcome/确认前警告/verbose 限额/净化/Activity 身份/精确 diff 预算）、subagent 测试 v1.2（外部 CUA 只做 UI 取证；M10 onIdle 归因、M11 交付证据）。批准记录见各文档状态/复核处置。
- **状态已落库**：多模态设计 `已批准 v2.4`；CUA 设计/测试 `已批准 v1.1`；subagent 测试 `已批准 v1.2`；UI 测试 `已批准 v1.0`。分析 D5 已按用户选择同步修订（首批取消 modifiers/组合键，后置另立设计）。只改 `.dsh/` 文档，未改源码/依赖/构建；已仅推 Gitee `origin master`。
- **基线真实结果（2026-12-15，源码 HEAD `819697e`）**：`cmake --build build --config Debug -j6` exit 0；`ctest --test-dir build -C Debug --output-on-failure -j6` **46/46 passed**，Total Test time 11.86s，exit 0；`.\bin\Debug\CLFCode.exe --version` 输出 `v0.10.1`，exit 0。这是旧功能基线，不是新功能通过。
- **下一步**：开实现分支（建议 `feat/multimodal`；若并行 C-low 用独立分支/worktree，完成后一次只合一个），从 M1 开始。每步保持可编译可回退，并更新本文件/重跑构建、全量 ctest、`--version`。

### M：多模态先行（关键路径，设计 §七 + v2.4 §4.11）

| 批次 | 内容 | 退出门禁/产物 |
|---|---|---|
| M1 | 原设计步骤 1-2：`CLFImageRef`（四持久字段 + 默认零 `CLFCuaCaptureTag m_cuaCaptureTag` transient）/`m_images`/配置字段/能力判定 + `CLFImageInput`（含来源 `m_source` 闭集、raw/encoded 命名常量） | 编译通过，I1-I8、L1 配置测试；不改其它消费者行为 |
| M2 | 原步骤 3-4：`read_file` 图片分支、executor 注入/抽取、软降落、A1-A6 相关 | F-img1~3、P1-P4、A1-A6 等；原 `read_file` 行为 |
| M3 | 原步骤 5 + §4.11：协议序列化、历史/预算、最终请求 manifest、tag/来源白名单、硬拒绝、一次性发送/失效 hook | P5-P10/W/C 相关；合成截图源测 manifest/一次性；read_file 原 3 轮不变 |
| M4 | 原步骤 6-9：事件 `m_images`/落库/event_log/重放/占位、`/vision`、`v2.4` 合同集成测试、全量回归、文档 | V1-V7、C/R/E、全量 ctest、`--version`；M 可交付，通知进入同步点 S1 |

- §4.11 不能留到 CUA 时才补：`m_images`/manifest/一次性语义属于 M 的接口，先落地并用合成/测试源验证；IMG 的真实 CUA 端到端仍留到 C-high。
- 每步保持可编译可回退；构建目录 `build/` 为 Visual Studio 18 2026 多配置，命令须带 `--config Debug`/`-C Debug`。

### C-low：CUA 独立底层（可与 M 并行的唯一工作包）

- 授权：G0 已批准 CUA 设计 v1.1 + 测试 v1.1。**仅新增** `src/CLFComputerUse/CLFCuaTypes|Protocol|Client`、`src/CLFCuaHelper/`、对应新测试和独立 CMake target；禁止编辑 `CLFTypes`/`CLFMessage*`/`CLFToolExecutor`/`CLFAgentLoop`/TUI/既有配置等共享文件（这些是 M/C-high/S 的写入区）。若单执行者无法真并行，则在 M4 后做 C-low，不改变后续依赖。
- C1（设计 §九步骤 0-1）：P0 竖切探针（自建 Win32 夹具截图/同步输入/代表应用记录）+ `clf_cua` 帧/协议/类型。
- C2（步骤 2）：`CLFCuaHelper.exe`：窗口/客户区截图缩放、路径清理、同步窗口消息、取消/shutdown；HT 核心。
- C3（步骤 3）：`CLFCuaClient`：Job/匿名管道/读线程、控制 cancel、超时 tombstone、Faulted；PT/CL。
- 退出门禁：PT-01~08、CL-01~10、HT 核心（可先做不依赖真实截图的 helper 部分）；输出独立可合并的提交，不接线到产品工具。

### 同步点 S1 → C-high：CUA 产品集成（建议在 M 完成后）

- 前置：M1-M4 全部绿并合并；C-low 完成并与 M 基线合并/解决冲突；此时才允许 CUA 改共享文件。之后若还需 M 修改或 subagent S0，须回到串行排队，不得同时改。
- C4（设计 §九步骤 4）：`CLFComputerUseManager` 状态机/generation、逐次窗口确认与 denied、Captured/Armed/Closed、Attempt/取消；配置 `computer_use.enabled`、`/computer` 命令、F12 急停、TUI 快照/ReplView 状态；tools 暂用 FakeBackend。验 CFG-01~03、CMD-01~06、MG-01~17、EX gate。
- C5（步骤 5 + §七接入）：六工具 schema/描述/安全摘要/提示词、`CLFComputerUse=3` 风险专用分支（先于旧策略）、插件边界、`PreparedCall::m_cuaAttempt`、结果映射；接真实 C-low + M v2.4（source/tag/manifest/一次性）→ IMG-01~09。验 EX-01~09、SEC-01~02；没有真实多模态时相关项保持 BLOCKED。
- C6（步骤 6-7）：L3 脚本化 E2E-01~12、LIVE-01 真实视觉模型冒烟（总共最多 2 次尝试）、CMP/P0 代表应用记录、全量回归、文档/CHANGELOG、回填 CUA 测试报告并由验收人签认。报告无签认不得宣称通过。
- **CUA 完成的标志**：M v2.4 + CUA v1.1 的阻断/高优先未决为零，除明确记录环境 BLOCKED/SKIP 外门槛用例 PASS，测试报告已回填；然后才按建议顺序进入 subagent。

### S0 / B / S1-S9：subagent 后置

- **S0 可独立**：回合终态/结构化结果（subagent 设计 §七 S0，验 qa_CLFAgentLoop 43 + E1-E9 等）。它仍改 `CLFAgentLoop`/TUI/事件/Writer，因此默认排在 C-high 完成后；如用户明确要先做 subagent，只能在 M4 后暂停 CUA 共享改动、先完成 S0，再继续，记录决定，禁止并行改同一文件。
- **B 缺口必须补**：设计 §七明确 `S1 依赖共享异步任务底座（§十）`；用户既定顺序为“共享异步任务底座 → 后台 shell → subagent”。当前 `.dsh/plans/` **没有该底座的已批准分析/设计/测试**（只有 subagent 设计里引用它）。进入 S1 前须开新计划（至少 analysis/design/test，按门禁批准并实现 B1，验收需满足 subagent 设计 §十的三条硬需求）。这是后续计划的**已知前置缺失**，不要把 S1 直接当可开工。
- **S1-S9**：按已批准 subagent 设计 v3 §七顺序，S1 Manager(fake child)→S2 真子 agent→S3 通知/落库→S4 唤醒/UI→S4b 无头 `--record`→S5 持久化对账→S6 命令/级联→S7 配置/提示词/文档→S8 A01-A08 无头真实 API→S9 M01-M11 交互验收/归档。S8/S9 的外部 CUA 只是操作/取证助手（测试计划 v1.2 §5.1），不是产品 CUA 依赖；M11 要等多模态落地。

### UI-L：长期 UI 信息显示优化（专题，不插队）

- **状态**：分析（含 DSHTerm 调研）**已批准**；`design/设计-UI界面信息显示优化.md` **已批准 v1.2**（含 §十三复核冻结）；测试方案 `test/测试-UI界面信息显示优化.md` **已批准 v1.0（2026-12-15，复核修订，90 项全部未执行/BLOCKED）**；不改代码。用户要求：现有扁平命令行式输出可读性弱、命令与执行输出/文件内容不分；新功能加入后子代理在何处显示、后台任务数量与进度；吸收 DSHTerm/DSH，但前后端功能分离，后端必要补充一并设计，必要时设中间协议/配置。v1.1 又按用户要求补充 **Claude Code CLI 2.1.345** 的滚动区内容丰富度/降噪参照。
- **设计草案要点**：新增不依赖 FTXUI/ANSI 的进程内 `clf_view` 展示适配层与版本化 `CLFViewContract v1`（不新增进程/NDJSON；未来外置 UI 才加 JSON codec）；TUI 只消费视图事件。后端保持领域事实：工具调用/结果/diff 元数据、耗时；活动只读 `ICLFActivitySource`/快照（subagent Manager 实现 + 子 loop 可选只读进度上报；后台 Job Manager 将来实现同一合同；CUA 状态独立不计任务数）；`ui.render_mode=auto|rich|plain`、`ui.color=auto|always|never`、`ui.activity_bar=true`、`ui.verbose=false`（调试实时全量）。显示 v1.1：默认滚动区更紧凑——工具同一逻辑块就地收敛，非 diff 结果只给摘要（读/搜/网页正文不刷屏、命令成功摘要、失败露首因诊断）；`Ctrl+O` 切换整个 transcript 详细视图（时间戳/模型/完整输入输出/全部重复组），不是只展开最近块；小 DiffCard 仍展示（≤24全显/大diff 12+6/最多60）；重复只读调用归并、瞬态进度不落历史，todo 仅在有内容时摘要且与活动分开；状态栏运行计数，F2 展开只读活动详情、`/tasks` 文本查看（F12/ESC/既有 Ctrl+T/Ctrl+R 不动）。实施分 V0 合同→V1 对话可读性→V2 活动后端→V3 活动 UI→V4 提升/远期 UI。
- **关键缺口**：当前 subagent 设计只提供完成通知、按需 `/subagent` 列表、任务名/状态/启动时间/完成时 tokens，无运行中阶段/当前步骤/实时进度事件；若要显示“进行到哪了”，后续设计必须为 Manager/执行循环补只读遥测合同。后台任务底座 B 还没计划，UI 需通用 Activity 抽象并等 B 适配。CUA v1.1 的 `电脑操作`/F12 状态是预留接入点，不是活动面板已实现。
- **用户指定样例（2026-12-15 补充）**：`E:\wjh_work\Project\ProjectClion\DSHTerm`（DSH 成熟后端上的 Node CLI，HEAD `cdd867c`、v0.1.17，只读参考）。其 `bridge.js` 把 DSH 富事件投影为 `PROTOCOL.md` 稳定帧，`tui.js` 消费；已落地按工具人话化的调用摘要（`⚙` 行）与结果（`✓/✗`）、前4行折叠+`Ctrl+O`/`/expand`、diff 卡（≤24 行全显、超出首尾折叠）、todo 单行条、状态栏仅在运行中显示 `↳N 代理`/`▶N 任务`+回合计时、窄窗优先级、ASCII spinner、`--plain`/`--no-color` 回退；`hello.ok`/重连清空运行计数。**可吸收信息架构与交互，不复制代码/不引入 Node/DSH。**
- **样例证明「不只是前端」**：diff 来自后端 `meta.diffs`、用量/上下文来自 DSH 投影、任务计数来自 `subagent/start|end`、`job/registered|settled`（并需过滤前台 job），当前 subagent 设计没有这些产品遥测。DSHTerm 目前也只显示计数、启终行、耗时与按需 `/jobs`（label/kind/耗时），**没有逐任务阶段/当前步骤/百分比**；CLFCode 要显示“做到哪”必须在自身后端补观测，不能只重画 TUI。详细对照见分析 §二。
- **v1.2 复核冻结**：独立架构+可测试性审查发现的阻断/高优先问题已收敛到设计 §十三：工具 outcome/metadata/warnings/CUA脱敏与状态映射、DiffCard 后端事实 owner 与24/12/6/60算法、块身份幂等、瞬态重试、Activity epoch+无锁不可变快照+active-only+progress 校验、类型化 subagent 通知 tap、配置/键位真值表、净化/宽度/详情上限；重复只读调用归并移为 V1b默认关闭，不属 V1 门槛。设计经复审通过为 **已批准 v1.2**（B1-B10 阻断已闭环）。
- **排期规则**：不改变当前 G0→M→C-high→S0→B→S1-S9。设计/测试批准后才实现。UI 实现会改 TUI/事件/工具结果等共享文件：应在 C-high 完成后的阶段边界安排；若要提前，需用户明确重排，不能与 CUA/S 并行同时改。子代理进度只读补充需与 subagent S1-S4 的实现/设计修订协调；后台 Job Manager 按本设计 UI 合同在 B 批次实现；不得等 UI 完成后另读子日志。
- 进展：2026-12-15 分析已批准；设计 v1.0→v1.1（Claude Code CLI降噪）→v1.2 经用户授权两轮独立审查修订并批准；测试方案 `test/测试-UI界面信息显示优化.md` v1.0 经批准前复核补充（outcome 独立表、确认前警告、verbose 限额、净化/Activity 身份精确 oracle 等）后于 2026-12-15 批准；全部 90 项未执行、含人工复核模板/证据字段，真实 subagent/后台依赖标 BLOCKED。未执行任何 UI 实现或测试；仍不插队主序。

### 共享文件与并行纪律（必须遵守）

- **禁止并行写同一批共享文件**；并行仅限 C-low 的新目录/新 target 与 M 实现分开，或 B 文档调研。合并顺序固定：先 M，再 C-high；S0/S1+ 不在同一时间窗改这些文件。
- 重点共享写入区：`src/CLFTypes/CLFTypes.hpp`、`src/CLFTypes/CLFEvents.hpp`、`src/CLFCore/CLFMessageCodec.*`、`src/CLFCore/CLFContext.*`、`src/CLFCore/CLFProtocolAdapter.*`、`src/CLFCore/CLFAgentLoop.*`、`src/CLFCore/CLFToolExecutor.*`、`src/CLFCore/CLFContextWindow.*`、`src/CLFCore/CLFSessionWriter.*`、`src/CLFCore/CLFSessionReplayer.*`、`src/CLFCore/CLFConfigLoader.*`、`src/CLFTools/CLFBuiltinTools.*`、`src/CLFTUI/CLFInputHandler.*`、`src/CLFTUI/CLFRepl.*`、`src/CLFTUI/CLFCommands.*`、`src/CLFTUI/CLFReplView.*`、`src/CLFTUI/CLFTerminalEventAdapter.*`、`src/CMakeLists.txt`/测试注册、`config/agent_settings.json`、系统提示词模板/README/CHANGELOG。具体以设计列出的为目标；开始每批前 `git status`，同文件有人工/其他会话改动先停下协调。
- `CLFMessage`/Codec/Events/工具结果按既批准约束**末尾字段追加**，不重排/删除发布枚举；CUA 不新增 `CLFEvents` 枚举（改 Repl 快照回调）。`CLFPluginApi` 不改 ABI。
- 每个可独立回退的步骤后：`cmake --build build --config Debug -j6` → `ctest --test-dir build -C Debug --output-on-failure -j6` → `.\bin\Debug\CLFCode.exe --version`；失败不要进入依赖它的下一步。真实 API 仅用于 V1-V7 / A01-A08 / LIVE-01 等获批节点，按既有费用授权控制次数；外部 CUA 辅助验收需用户在场签认，INCONCLUSIVE/BLOCKED 不是 PASS。

## 文档状态与依赖（当前事实）

| 主题 | 分析 | 设计 | 测试 | 当前状态 |
|---|---|---|---|---|
| 多模态图片输入 | `.dsh/plans/analysis/分析-多模态图片输入机制调研.md`（已批准） | `.dsh/plans/design/设计-多模态图片输入.md`（**已批准 v2.4，2026-12-15 复核修订**） | 设计 §六（§6.2 外部 CUA 辅助验收）；§4.11 产品 CUA 合同 + §6.1 S1-S10 | **已批准，未实现；下一步 M1** |
| CUA 电脑自动操作（产品功能） | `.dsh/plans/analysis/分析-CUA电脑自动操作.md`（已批准，D1-D8 锁定；**D5 经用户 2026-12-15 批准收窄**：首批无 modifiers/组合键） | `.dsh/plans/design/设计-CUA电脑自动操作.md`（**已批准 v1.1，复核修订**） | `.dsh/plans/test/测试-CUA电脑自动操作.md`（**已批准 v1.1**，93 用例，全未执行） | **已批准，未实现**；按主序 C-low 可并行 / C-high 等 S1 |
| subagent | `.dsh/plans/analysis/分析-subagent机制与实现要点.md`（已批准） | `.dsh/plans/design/设计-subagent机制与实现.md`（v3 已批准） | `.dsh/plans/test/测试-subagent-触发场景.md`（**已批准 v1.2，复核修订**） | 测试已批准，未执行；S1 还要先补 B |
| 共享异步底座 + 后台 shell | **缺活跃计划** | **缺** | **缺** | 进入 S1 前的计划缺口（见 B） |
| UI 界面信息显示优化（长期） | `.dsh/plans/analysis/分析-UI界面信息显示优化.md`（已批准，含 DSHTerm 调研） | `.dsh/plans/design/设计-UI界面信息显示优化.md`（**已批准 v1.2**） | `.dsh/plans/test/测试-UI界面信息显示优化.md`（**已批准 v1.0，复核修订**，90 项，未执行；含人工复核模板） | 分析/设计/测试均已批准；未实现；不插队 M/C/S |

- **依赖方向**：产品 CUA 要看到截图必须依赖多模态 v2.4 §4.11（`m_images`、来源/硬拒绝、最终成功请求 `CLFImageDeliveryManifest`/transient captureTag、一次性 sidecar）；多模态产品实现不依赖产品 CUA；多模态验收可选的外部 CUA 是已有外部助手，人工可替代。subagent 依赖 M/共享底座，不依赖产品 CUA。
- CUA 已锁定要点（详见设计 v1.1）：Windows、默认关闭、core Manager + 独立 `CLFCuaHelper.exe`、仅窗口定向同步消息；**每次截图/每动作单独确认且只消费一次**（无长期 grant）、Captured→成功请求实际送达→下一工具批 Armed→动作/批次结束 Closed；F12 为唯一终端内急停（需 TUI 焦点）；动作只报 `dispatched_unverified`/partial/uncertain；`CUA_PARTIAL` 不作错误码；预算 `N×250ms+1500ms`（父+500ms，cancel grace2s）。**D5 收窄**：`computer_press_key` 仅 `window_id,key` 单键，无 modifiers/组合键；标准 Edit Ctrl+A 探针不生效，可靠组合键后置另立设计。设计还冻结：隐私安全摘要在 emitToolStarted 之前；run/finalize CUA 状态专用显示与 ok 规则（含 prepare-Fallback error）；responseId/onTurnEnded/captureSeq；§2.2 可注入 Backend/Clock/Confirm/Probe/Transport 与 `clfcua_helper_core`/`qa_CLFCuaHelperCore`、纯 `CLFCuaBudget`；截图不做全零/低熵像素判失败。多模态 v2.4 §4.11 与 S1-S10 同步。
- 测试报告状态：CUA 测试文档是**已批准方案与空白报告模板，全部 93 项未执行，无实测结果**；待实现后（C-high 的 C6）真跑回填。G0 新实测基线为 **ctest 46/46（2026-12-15，v0.10.1）**、`--version` 输出 v0.10.1；它是旧功能基线，不是新功能已通过的证据。

## 已完成（阶段记录）

1. CUA 产品功能分析：2026-12-15 用户批准，D1-D8 按建议值锁定；分析中的残留草案措辞/版本引用已澄清，决定未变。
2. CUA 设计与测试经两轮独立复查修订为 v1.1；**2026-12-15 批准前复核再修订后批准**：闭合隐私摘要顺序/显示/ok 分支、responseId/onTurnEnded/captureSeq、测试 seam/Transport/HelperCore、纯黑截图误判，D5 经用户批准收窄（无 modifiers/组合键）；93 项全未执行。
3. 多模态设计 v2.4 经批准前复核修订后于 2026-12-15 批准：保留 v2.3 外部 CUA 测试执行修订，新增 §4.11 产品 CUA 截图接入硬合同；修 responseId/tag 唯一/可信来源/sticky 重试/wrap-up/历史先于窗口估算，新增 S1-S10 本地合同测试；`read_file` 原软着陆/三轮回看不变。
4. subagent 测试计划 v1.2 经批准前复核修订后于 2026-12-15 批准：外部 CUA 仅作界面操作/截图，日志/PID 由验收人脚本收集；M10 onIdle 归因需确定性验证、M11 需不可猜测视觉事实+实际交付证据；原批准设计 v3 的功能/发布门槛未改，当前仍只 L0 预演有历史结果，A/M 未执行。
5. 更早历史：v0.10.1（2026-11-05）HTTP415修复；v0.10.0 事件化重构；v0.9.x/v0.8.x 等见 `.claude/progress.md`。2026-12-14 原多模态 v2.2/subagent v3/analyses 已批准，都在 Git 历史。
6. 长期 UI 专题：2026-12-15 新增《分析-UI界面信息显示优化》，按用户指定补 DSHTerm 样例调研后经用户同意吸收并批准；设计经 v1.0→v1.1→v1.2 两轮独立审查修订后批准（前后端分离、进程内 view contract、后端工具/活动观测补充、配置/回退、V0-V4 分期）。测试 v1.0 经批准前复核补充（outcome/确认前警告/verbose限额/净化/Activity身份/精确diff预算等）后于 2026-12-15 批准，90 项全部未执行；未改主序、未实现。
7. **G0（2026-12-15）**：用户授权复核后批准全部待批草案并同步分析 D5 收窄；基线 Debug 构建 exit0、全量 ctest 46/46、`--version` v0.10.1；文档提交并仅推 Gitee `origin master`。
8. **M1（2026-12-15，feat/multimodal）**：`CLFTypes.hpp` 追加 `CLFCuaCaptureTag`/`CLFImageRef`（四持久字段+transient tag）、`CLFMessage.m_images`、`CLFToolResult.m_images`、`CLFAgentConfig` 三字段；新增 `CLFImageInput.hpp/.cpp`（probe 魔数/大小、data URL base64、textOnly/最近 rounds 历史裁剪、encoded 预算最旧降级、kMaxRawImageBytes 与 encoded 常量分开）；`CLFConfigLoader` 表新增 `agent.image_input/vision_models/image_history_rounds`。新增 `qa_CLFImageInput`（I1-I8，8 test/105 asserts 通过）并扩展 `qa_CLFConfigLoader`（29 字段 + L6 缺省 + L7 类型不符）。全量 47/47 通过。未改 read_file/executor/协议/事件/落库（留给 M2-M4）。
9. **M2（2026-12-15，feat/multimodal）**：`CLFFileOpsHandlers.cpp` read_file 新增魔数图片分支（PNG/JPEG/GIF/WebP，raw>10MiB 软提示不报错；只回 path/mime/size images，不读图/base64；文本路径原样），插件 read_file 描述更新；`CLFToolExecutor` 构造末尾可注入 `imageInputAllowed`（空=fail-closed），run 内从结果 JSON 抽取并剥离 images（仅实际工具名 read_file 可附图；宿主强制 source=`tool:read_file`，忽略生产者自报；其它工具 images 一律剥离不附图），门禁不过清空 images 并在 content 追加 `[图片已跳过: …/vision on…]`（仍 success 文本软降落），放行写 `CLFToolResult.m_images` 且 ToolFinished 事件 `m_images` 同步；`CLFAgentLoop` 新增 `isVisionCapableModel()`（vision_models 精确忽略大小写 + 名称含 flash 兜底）、atomic `m_imageInputEnabled` 及 set/is，executeToolCalls 注入 `[this]{atomic && isVisionCapableModel}` 并把 result.m_images 传给 `CLFContext::addToolResult`（新增末尾默认空 images 参数）。`CLFAgentEvent` 末尾追加 m_images（枚举不动）。实测全量 47/47、11.73s、`--version` v0.10.1。协议/历史裁剪接入/落库/`/vision` 命令留 M3-M4。
10. **M3a（2026-12-15，feat/multimodal，部分完成 M3）**：`CLFImageInput.hpp` 增 `CLFImageDeliveryManifestItem/Manifest`；`CLFProtocolAdapter::buildChatRequestWithManifest` 实现 P1-P8 主体（user 图 content 数组、tool 段末聚合 user、失败文字块、manifest 含实际编码图+toolCallId+captureTag、旧buildChatRequest包装）；`estimateTokensForMessage` W1 每图1024；`CLFAgentLoop::buildRequestBody` 返回 `CLFProtocolRequestBuild`，实现 strip/wrapUp/历史策略（session atomic&&vision）→窗口→encoded预算→adapter；`requestAssistantTurn` 使用新 build；`httpErrorResult` 图片关键词首次错误 sticky 剥图重试一次（实测 sync 路径；流式未单独测试）；`prepareTurn` 重置 fallback。新增 P1-P8、W1、sync P8/P9 集成测试；全量 47/47 11.79s。**未完成 M3b**：manifest 尚未接入 Manager/responseId 分配/交付回调/一次性 sidecar/CUA tag 失效 hook；流式剥图/hello boundaries未专门验证；M4 全部未做。
11. **M3b（2026-12-15，feat/multimodal）**：`CLFImageInput.hpp` 增 `CLFImageTurnEndReason`/`ICLFImageDeliveryObserver`；AgentLoop 增 `setImageDeliveryObserver`（非拥有）、`m_nextResponseId` 单调分配、`requestAssistantTurn` 在完整合法响应 finalize Continue 后分配 responseId、对 manifest 标记内存 spent 并回调 onImagesDelivered；`notifyImageResponseFinished` 在工具批结束/无工具/结论break/异常catch后回调；runTurn RAII `onTurnEnded(reason)` 覆盖所有退出；`buildRequestBody` 对 spent/零 tag CUA 图占位不重发（wrapUp 全 CUA 占位）；新增 Fake observer 集成测试（CUA tag gen7/seq11 → delivered(responseId1) → finished1 → Normal；第二回合只占位不重发、delivered不增、finished2、responseId2；HTTP400致命错误无交付、ended Error）。全量 47/47 11.80s，`--version` v0.10.1。随后补强测试（单独提交）：/vision off→on 后 spent 仍占位；wrap-up 仅待交付 CUA 图占位、普通 read_file 图仍 base64 发送、wrap-up 不二次交付、onTurnEnded(WrapUp)；最终全量 47/47 11.73s。M4 待做。
12. **M4（2026-12-15，feat/multimodal，实现/自动化完成，实机待验收）**：`CLFMessageCodec` images 四字段往返（turn 行/messages；event_log 可选 images；未知 source 丢弃、缺省 source 归一 read_file、tag 不写不回）；`CLFSessionWriter` 写 turn tool images 与 event_log images；`CLFSessionReplayer` 新文件以 event_log 为权威、老文件 turn 兜底恢复 HistoryToolTrace.m_images（tag 恒零、不因 turn 重复）；`CLFTerminalEventAdapter` ToolFinished 与 HistoryToolTrace 渲染 `   ⎿ 图片: path (size)`（不输出 base64/tag）；`/vision [on|off]` 命令已注册并有 M10；配置 README 三键/示例、模板 `agent_settings.json` 三键、CHANGELOG 未发布段落。新增 qa_CLFImagePersistence（C1/C2/C3/R1/R3）、adapter E1/E2、dispatcher M10；全量 **48/48 passed 11.90s**、构建 exit0、`--version` v0.10.1。**V1–V7 实机未执行**；M 批次尚未整体签收，CUA `computer_*` 仍 C-high。
13. **V1–V7 真实实机验收完成并签认（2026-12-15）**：在专用工作区用真实 deepseek-flash/deepseek-v4-pro 与交互 TUI 执行，全部7项执行结论 PASS；证据包见上，含报告/截图/会话/redacted配置/SHA256。共10个新 assistant turn。V3 回答附带错误自述已记录为模型元叙述异常、不改变结构化证据与 V3 判定。用户明确确认签字；M 完成，下一步 C-low。
14. **C-low 切片 C1a（2026-12-15，feat/cua-low）**：新增 `clf_cua` 静态库（仅 `CLFCuaProtocol.cpp`）+ `qa_CLFCuaProtocol`；实现 CUA 帧 `4B LE len+UTF8 JSON`（请求≤64KiB/响应≤256KiB、NeedMore 半帧不预分配、超限/零长/坏 JSON 拒绝）、方法白名单/严格顶层与 error/cancel 字段校验、hello 严格校验、纯预算函数（无 modifiers；press_key 固定2事件）。仅 cmake 注册新 target，未改共享源码语义；全量 49/49、11.70s。尚未做核心 helper/client/PT-05 状态机等，C-low 未完成。

## 同步说明

- 本轮（2026-12-15）只写 `.dsh/` 活跃文档（含分析 D5 范围修订）；`.claude/plans/` 原文和 `.dsh/plans/**/archive/` 未改。批准/基线记录已提交并仅推 `origin master`（Gitee）；后续提交/推送仍仅在用户要求时做。
- `文档关联/状态` 与 `.dsh/plans/README.md` 保持一致；若后续批准或推进批次，同时更新两处。
