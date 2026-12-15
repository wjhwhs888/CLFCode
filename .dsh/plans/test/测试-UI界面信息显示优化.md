状态：已批准

# 测试-UI界面信息显示优化（方案与空白报告模板）

- **日期**：2026-12-15；**方案版本**：已批准 v1.0（2026-12-15，经批准前复核修订；处置见 §八）。
- **被测设计**：`.dsh/plans/design/设计-UI界面信息显示优化.md` **已批准 v1.2**（含 §十三复核冻结契约，冲突以 §十三为准）；分析已批准。
- **当前状态**：**测试方案已批准（2026-12-15），全部 90 项仍为未执行（NOT RUN）或 BLOCKED；没有任何实测 PASS。** UI 设计相关源码（`CLFView`、`CLFActivity*`、ui 配置、rich renderer 等）尚未实现；本专题为长期线，不插队当前主序，实施按设计分期在阶段边界排入。本文不是通过报告。
- **范围**：长期专题的 V0/V1 核心（视图合同/投影/渲染、降噪、详情/verbose、配置、回退）给出可执行 oracle；V2 活动合同/真实 subagent/后台任务分阶段，依赖未满足项标 `BLOCKED`，不得用 fake PASS 冒充真实采集通过。V4/外部 UI 不设首期门槛。人工复核单列 §六，需记录签认与证据。
- **测试层级**：`L0` 纯函数/类型投影（无 FTXUI、无 ANSI 值）；`L1` 纯 renderer/FTXUI Screen 快照；`L2` 真实 core/Manager + scripted transport/临时文件/假时钟集成；`L3` 真实 TTY 人工视觉/交互复核（见 §六）。不依赖真实 LLM/真实 API；不把随机 token/墙钟 sleep 当断言。
- **优先级**：P0 安全/事实正确/阻断发布；P1 主要体验与兼容；P2 边界/易用性。必要性：M=人工复核，其余可自动/脚本辅助。

## 一、准入门禁、依赖与证据规则

1. 设计已批准；本测试方案已于 2026-12-15 批准；实现完成并自测、构建后，才可按本表执行。任何时点未执行都写 `NOT RUN`，环境/依赖缺失写 `BLOCKED`，不得写 PASS。
2. 确定性优先：时间为 `ICLFClock::steadyNowMs()` 注入假时钟；Activity 刷新用显式 pump/dirty 消费；并发用栅栏/大量重复压力辅证；不 sleep 猜。`L0` 投影结果用字段/语义 tone/块数断言，不把整段 ANSI 当数据。
3. 证据：每个自动用例记录运行日期/构建（Debug 配置+commit）/测试 target/命令/退出码/日志摘要；失败保存最小输入与 expected/actual。报告模板见 §七；**只填实际观察，未执行保持 NOT RUN**。
4. 兼容隔离：旧 `legacy` 路径既有 qa 断言保留；rich golden 必须显式 `render_mode=rich` 且注入 TTY/宽度，不能靠 ctest 非 TTY 的 `auto→plain` 绿灯。新增 `/tasks`/帮助提示时允许更新命令注册表全集的预期，但须由实施该批在同一评审中明确记录，不静默删旧断言。
5. 人工项必须在实际终端/真实场景复核并留脱敏证据；金丝雀/截图不能替代不变量 FAIL，自动断言也不能证明“好看/好读”。

## 二、确定性用例（L0/L1/L2）

### 2.1 CFG 配置、模式、颜色、CLI（V0）

| ID | 前置/输入 | 操作 | 预期 oracle | 优先级 |
|---|---|---|---|---|
| UI-CFG-01 | 缺 `ui` 节或全缺省，注入交互 TTY | 解析配置并解决模式 | `render_mode=auto`、`color=auto`、`activity_bar=true`、`verbose=false`；不改变其他配置 | P0 |
| UI-CFG-02 | `render_mode="bogus"`、正确类型 | 解析 | 回退 `auto`；logger/启动 stderr 恰一次 warn；不崩溃/不启用未知模式 | P1 |
| UI-CFG-03 | `ui` 枚举为数字/布尔/null/对象，未知 `ui` 字段 | 解析 | 类型不符按现有 loader 规则忽略；非法枚举回退 auto 仅限字符串非法值；未知字段忽略，其余配置正常 | P1 |
| UI-CFG-04 | 假 TTY 状态矩阵：交互 TTY/仅 stdout TTY/非 TTY | `auto` 解析 | 仅 stdin/stdout 均交互 TTY→`rich`；否则→`plain`；`--prompt`/`--prompt-file` 不进入该路径且仍只输出最终答案 | P0 |
| UI-CFG-05 | 显式 `rich` + 非 TTY；显式 `plain`/`legacy` + TTY | 解析/启动决策 | rich 非 TTY→plain + warn 一次；plain/legacy 按指定；不自动把 rich 降成 legacy | P1 |
| UI-CFG-06 | `color=never`/`always`/`auto` × TTY/非TTY × `NO_COLOR` 非空/空 | 解析并查渲染样式 | auto 仅 TTY且无彩环境才彩；never 无颜色属性/ANSI；always 非TTY可带色但非空 NO_COLOR 永远抑制；空 NO_COLOR 不抑制；`--no-color`=never 最高 | P0 |
| UI-CFG-07 | `verbose=true` × rich/plain/auto→plain；`activity_bar=false` | 解析/视图 | verbose 只在有效 rich 改变默认展开；plain 忽略不报错；activity_bar=false 隐藏条、F2 no-op、`/tasks` 仍可读 snapshot、通知/采集不停 | P1 |
| UI-CFG-08 | 配置 `render_mode=plain` 且传 `--plain`；配置 rich 且传 `--plain`；配置 auto 且 `--no-color` | 同时启动 | CLI 合法 flag 覆盖配置对应值；其余值保持；不影响工具/模型 | P1 |
| UI-CFG-09 | `--prompt`/管道/重定向 stdout | 启动非交互 | 仅最终回答行式输出，未新增完整工具流/ANSI/进度；旧脚本可读 | P0 |
| UI-CFG-10 | 配置只读对照：无 ui / 任意 ui | 比较 core 模型请求、工具策略、会话 JSONL | 表现配置不改安全/模型/持久化内容（除显示选择外） | P0 |

### 2.2 VIEW 投影：工具摘要、事实缺失、脱敏（V1，§十三 13.1/13.2）

| ID | 输入事实（合成领域事件） | 预期 oracle | 优先级 |
|---|---|---|---|
| UI-VIEW-01 | `read_file` Success，完整元数据 path=src/a.cpp actual 1-20 returned=20 size=1200 | 紧凑仅 1 个工具卡、标题摘要含 read_file/path/1-20/20行/1.2KB；正文文件内容不在 compact；同卡运行中→终态不新增块；假时钟：确认等待+排队 500ms、handler 100ms → 只显示 handler 的 100ms（`m_durationMs` 不含确认/排队，缺字段则不显示） | P0 |
| UI-VIEW-02 | read 请求越界/实际范围被 clamp、total 未知、size 未知、truncated | 用 actual 范围，不显示请求上限冒充；未知字段省略；截断标记真实；不输出正文 | P1 |
| UI-VIEW-03 | read_file 返回图片 m_images 或二进制/base64 | compact 显示图片占位/元数据，不打印 base64；view attachment 只有四持久字段（path/mime/size/source），绝无 captureTag | P0 |
| UI-VIEW-04 | search Success countsExact 命中12行/4文件；countsComplete=false；合法零命中；失败 | 精确显示 `12 处 · 4 文件`；不完整显示 `≥`/部分，不冒充全量；零命中 Success 显示 0；Failure 用 ✗ 首因，不把 `[Error]` 文本自动当权威 | P0 |
| UI-VIEW-05 | list_directory entryCount=3 完整/截断；web_fetch HTTP200/404、最终URL、标题含控制符、缺 title/size | 列表摘要3项/≥N；web 状态来自 outcome，HTTP 值独立展示不另判成败；缺失字段省略；标题净化；不扫正文猜 | P1 |
| UI-VIEW-06 | execute_command 成功输出2非空行、3行、0行、CRLF多空行 | ≤2行内联（摘要+行）；>2仅摘要行数；0显示无输出；计数=归一LF去尾空后非空行，不含尾部空行误差 | P0 |
| UI-VIEW-07 | execute_command Failure 普通退出码、stderr空/stdout有诊断、超长错误；白名单 grep exit1 正常无命中；normal exit1 | Failure 显示 ✗、退出码、最多3行首因；有stderr优先；白名单 exit1=Success显示 ✓ 退出1（正常结果）不误红；普通exit1=✗；不把 stdout 与 stderr 混算 | P0 |
| UI-VIEW-08 | timeout/cancel/permission denied/validation/spawn failed/unknown/no exit code | 分别用真实错误类别+对应状态符（✗/⏹/?），绝不显示 `退出 N` 当有退出码；权限/未知/预览错误不假红为进程失败 | P0 |
| UI-VIEW-09 | typed warnings/blocked/notExecuted/errorCode/reason；旧 warningText/displayError 且无 typed | 新字段显示提醒/原因/阻断；安全/副作用提醒不丢；缺 typed 时兼容显示旧原文；Success 带 warning 仍显示警告；旧路径仍输出原样。**确认前安全提示（设计 §13.9 B4）**：合成 typed 安全/远端副作用 `m_warnings[]`+确认原因 → 旧确认 UI 在调用 handler 前显示逐字净化文本；拒绝时零 handler 执行且结果保留 blocked/reason/warning；允许执行后结果仍保留 typed 警告；仅旧 `warningText` 无 typed → 确认前原样显示兼容文本不丢失；不得仅凭 stdout 猜警告 | P0 |
| UI-VIEW-10 | tool result meta 全部缺失、factsComplete=false、只旧文本 | 通用安全摘要（名+安全目标+结果+可得统计），不造 N/耗时/退出码/计数；旧文本回退；历史缺 ID 不误并 | P0 |
| UI-VIEW-11 | todo_write 成功/失败、compress_context 成功；verbose 开 | compact 不绘制成功簿记块但 store 保留供详情；失败仍显示；verbose 同 Ctrl+O 可见且不重复块 | P1 |
| UI-VIEW-12 | 未知插件工具参数含 JSON 密码/type_text/路径等；安全标量白名单 | generic 只安全名+白名单短标量；不 dump raw JSON/密钥/正文；Failure 首因仍可读；不会臆造文件/命令类型 | P0 |
| UI-VIEW-13 | `computer_type_text` 传 canary `SECRET-TYPE-987`；其它 computer_* raw args/窗口消息 canary；m_cuaStatus 全枚举 ok/captured/dispatched_unverified/partial/uncertain/cancelled/error | **所有**块 title/subtitle/lines/copyText、详情、verbose、活动进度、错误日志均不含 canary/raw args；仅安全 action 摘要；映射独立保留：dispatched_unverified→`↗ 已派发·未验证`、partial→`◐ 部分完成`，二者均不合并成 uncertain、不显示 ✓；captured 写「已捕获（不代表动作成功）」；其余按 §13.1 表；F12/confirm 提示仍保留；**截图内文字/图像字节**：夹具图片内嵌唯一可识别文字/字节哨兵，所有视图块/详情/verbose/复制/copyText/错误日志均不得出现该串或 base64（UI 不解码图片） | P0 |
| UI-VIEW-14 | assistant 正文/violation text 含 ANSI 控制码和伪造 `✓ execute_command` 行，工具输出同含 | 宿主才生成顶层工具块；原文不变成第二个系统块/不改变颜色/不清屏/不置标题；只作数据文本安全显示；真实块数与状态不被内容影响 | P0 |
| UI-VIEW-15 | 2000 个不同插件调用名/超长名称/空名/emoji名称/CJK路径 | 摘要安全截断≤宽度/名称有限；不崩不越界；空名用 `tool` fallback；不把未知工具当可归并 | P1 |
| UI-VIEW-16 | `m_outcome` 六值 × 工具名/退出码独立表：Success、Failure、Cancelled、Uncertain、DispatchedUnverified、Partial；含 grep exit1+Success 与 grep exit1+Failure；非 CUA 工具也返回 DispatchedUnverified/Partial | 后端 outcome 决定符号/文案，UI 不由工具名/退出码推断：Success→✓、Failure→✗、Cancelled→⏹、Uncertain→?、DispatchedUnverified→↗「已派发·未验证」、Partial→◐「部分完成」；grep exit1+Success 显示 ✓ … 退出 1（正常结果），同名同码 outcome=Failure 显示 ✗；无色/ASCII fallback 逐字 `[OK]/[FAIL]/[STOP]/[?]/[sent-unverified]/[partial]`；processExitCode=null 不造 `退出 N` | P0 |

### 2.3 块身份、更新、流式、瞬态（§十三 13.3/13.4）

| ID | 场景 | 预期 oracle | 优先级 |
|---|---|---|---|
| UI-ID-01 | Started(callId c) → Finished(c same turn) | store 该卡从 Running 变终态，工具卡数=1；非工具用户/助手块不受影响 | P0 |
| UI-ID-02 | 同一 Finished 同态重复两次/同文本 final 重复 | 幂等：块数、内容、顺序、revision 不因重复改变；无重复打印 | P0 |
| UI-ID-03 | 工具终态后再来迟到 Updated/第二次相反终态；不存在 callId 的 Updated | 忽略迟到，不复活/不翻转；仅诊断日志可记；不存在 ID 不新建幽灵块 | P0 |
| UI-ID-04 | Finished 无 Started；Started 后只有取消/断开 | 前者直接 closed 显示终态；后者保持 Running 后按明确取消变 ⏹，resume 历史不显示 Running | P1 |
| UI-ID-05 | 两并行工具 c1/c2 Started 顺序，Finished 反序 | 按 (turnId,callId) 分别收敛；不串行/不交叉内容；块顺序按原始 start 稳定 | P0 |
| UI-ID-06 | 同 callId 不同 turnId | 两卡独立，不互相覆盖 | P1 |
| UI-ID-07 | assistant 流式 delta 多次→final 全文；无 final 的残片 | 同一 assistant:turnId 块追加预览、final 替换全文，块数始终1；无重复前缀；缺 final 不出现幽灵第二块 | P0 |
| UI-ID-08 | 旧 History 无 ID/重复历史事件 | legacy 逐条独立，不合并；重复历史重放幂等不双卡（按现有 replay 规则） | P1 |
| UI-TR-01 | retry一次失败(TransientStatus)→成功正文/工具结果 | 普通记录无瞬时错误块；临时槽清空；最终成功只一块 | P0 |
| UI-TR-02 | retry耗尽：多次 TransientStatus→一个 FinalError | 多次瞬时只更新槽/不增块；最终仅一个 FinalError 块；普通记录不残留每次重试行 | P0 |
| UI-TR-03 | 同一失败同时给 TransientStatus 与 FinalError | 只落一个 FinalError；不双报瞬时+最终 | P1 |
| UI-TR-04 | 多次 heartbeat/spinner/滚轮重绘（含 ASCII spinner 帧序列，注入钟/manual pump） | 块列表/顺序/`CLFViewStore` 的内容 revision 不变（勿与持久 history revision 混用）；仅帧/计时改变；无新增 transcript 行；ASCII spinner 帧按钟推进而未经 pump 不改块 | P0 |
| UI-TR-05 | Fake notifier 多次快速触发后 pump；notifier 在锁外抛异常/重入 dirty | 异常捕获不影响发布；重入不死锁；下一次 pump 可见最新 terminal；不在渲染线程回调源内部 | P0 |

### 2.4 DIF diff 卡与详情（§十三 13.2）

| ID | 输入 changed lines C 或结果事实 | 预期 oracle | 优先级 |
|---|---|---|---|
| UI-DIF-01 | update C=0/1/24 | C≤24显示全部 +/− 行；标题计数 added/removed 精确；不含 context/header | P0 |
| UI-DIF-02 | update C=25、added/removed 组合；C=24→25边界 | C25 首12+`… 折叠 7 行改动`+末6=18改动行；提示数 F=C−18；C24全显无提示 | P0 |
| UI-DIF-03 | 单工具多文件 diffs，全局预算消耗的是**已按单文件折叠后的可渲染改动行**；≤24夹具：24+24+11（59）、24+24+12（60）、24+24+13（61）；跨文件夹具：C=50 的文件按 DIF-02 只渲染 18 行（12+折叠提示+6，提示算不计入预算），再加 C=20 仅共 38 行不触发预算；预算内截断夹具：C=50(渲染18)+C=24(渲染24)+C=24(仅前18行放入预算) | 59/60 全部显示无省略提示；61 按序显示前 60 后追加唯一一行 `… 其余改动已省略 · Ctrl+O 查看详情`；C=50 参与预算的是 18 而非50，单文件头/折叠提示不计入60，18+20=38 不出现总省略；18+24+24 的第3文件只展示可完整放入的18行至恰好60，余6行不展示并出现总省略提示；不取半行/不越界/不重复/不丢前面 | P1 |
| UI-DIF-04 | factsComplete=false 或后端截断；分别触发后端 `CLFDiff` 的渲染200行/源3000行/500KB 边界及其内侧对照 | 不显示精确 +N−M（用 +? 或省略），不称完整；详情标截断原因且不得补造计数；边界内侧仍 factsComplete 如实，命中任一边界置 false+原因 | P0 |
| UI-DIF-05 | create N=0/1/24/25；delete；空文件；binary/无效编码 | create按同阈值展示 + 行，N=0一行空文件；delete对称−；binary仅操作+path+可选size+不展示，不造假+N | P1 |
| UI-DIF-06 | 后端完整 retained diff 超过普通视图（含 context），详情查看；detail 超256KiB/单块或全store超8MiB | 详情显示全部后端保留（不受24/60限）；命中上限显示详情已截断并丢最旧详情保留摘要；copyText 只含实际保留文本，不含装饰 | P1 |
| UI-DIF-07 | clf_view 链接/包含关系检查 | `clf_view` 只依赖 `clf_types`/标准 header，不链接 `clf_capabilities` 或 core；diff 来自后端纯数据 fact | P1 |

### 2.5 DETAIL/KEYS/SAN/RENDER（§十三 13.7，V1）

| ID | 场景 | 预期 oracle | 优先级 |
|---|---|---|---|
| UI-DET-01 | Ctrl+O 于 compact，再按 Ctrl+O；期间多块；流式中切换 | 切到全局 detailed 同一块数/顺序；两次切回恢复 compact 同锚块ID+偏移(clamp)；不增删/重复块/不打断流 | P0 |
| UI-DET-02 | Live assistant 首delta+wall clock，模型中途切换；历史有/无 timestamp/model | live 各块以首帧注入时钟/当时模型快照；历史仅当持久字段有才显示，缺则两者省略，不用全局 header 冒充 | P1 |
| UI-DET-03 | 详情获完整安全 stdout/file/excerpt/diff；复制块 | detailed 含对应原文；copyText 纯文本含换行、不含宿主图标/边框/缩进/ANSI；超限标 truncated 不复制已丢内容 | P0 |
| UI-DET-04 | detail 打开时新确认激活；F2/Ctrl+O/F12/Esc/y/n 分别按 | 确认中 y/n/Enter/Esc/Ctrl+C 仍归确认，F2/Ctrl+O 不消费不切换（用户可先答确认再 Ctrl+O，不丢详情）；F12 始终最先仍急停；详情只读不改确认结果 | P0 |
| UI-DET-05 | 输入框有文本、拖选态、pending paste、busy 时按 F2/Ctrl+O/Ctrl+T/Ctrl+R/Esc | F2/Ctrl+O 作为控件不插入字符/不取消回合/不清输入；拖选优先原语义；Ctrl+T/R/Esc 原语义；不丢粘贴缓冲/不双输入 | P0 |
| UI-DET-06 | plain 渲染下按 F2/Ctrl+O；legacy 下；activity_bar=false 按 F2 | plain F2/Ctrl+O no-op 不吞普通输入；legacy 原行为；activity_bar=false F2 no-op，但 `/tasks` 有输出 | P1 |
| UI-DET-07 | verbose=true rich；再 Ctrl+O；和 compact 对比；verbose 分别触达 256KiB/块、8MiB/全 store、超限丢最旧详情与截断标记 | verbose 默认展开所有工具完整安全 input/output（含薄记成功块），块身份/数同 compact；Ctrl+O 同内容不重复；仅切换投影/默认展开；CUA 仍脱敏；verbose 与详情共用同一保留上限：边界内全显示，超限按策略淘汰最旧详情并显示 `… 详情已截断（后端/显示上限）`，copyText 只含实际保留字节、不称完整原文 | P0 |
| UI-DET-08 | 全部宽度 20/40/80/120 产生各类块（含长路径/命令/失败/diff/activity） | 每行 displayWidth≤终端宽；不破UTF8/CJK；窄窗优先保状态符/失败首因/计数；不把失败裁成成功；`<20` 可退最简但不崩溃 | P1 |
| UI-DET-09 | 注入 ESC/CSI/OSC/BEL/BS/NUL/CRLF/孤立CR/TAB/C1/DEL/双向控制符(U+202A–202E,U+2066–2069)/无效UTF8/零宽组合符/不可测宽字符/超长无换行；逐类金丝雀 | 精确字节：CRLF与孤立CR→LF；除LF外 C0/DEL/C1/ESC/CSI/OSC/BEL/BS 每字节显示两位大写 `\xHH` 文本（NUL→`\x00`）；TAB从当前列补空格至下一4列停靠位；双向控制符→`\uXXXX`（大写四位）；无效UTF8/孤立代理→U+FFFD；零宽组合符随基字符保留不单独丢弃并按现有width函数计宽；width函数无法测宽→U+FFFD；不执行终端控制/不逃出数据块；超长详情按宽硬换行不丢；plain/rich 均应用同一净化 | P0 |
| UI-DET-10 | color=never/NO_COLOR 下各角色+失败/diff | 输出无颜色属性/ANSI；角色靠文字/符号/缩进仍可辨（自动断言角色符号/文本 token 存在，观感由 M 项判） | P1 |
| UI-REN-01 | 现有 legacy 路径全部旧 qa；显式 rich golden | legacy 原断言全绿；rich golden 显式 rich 执行，不靠 auto 在非TTY选 plain；旧文案未静默删 | P0 |

### 2.6 ACT Hub/Projector/UI（V2a/V3 确定性部分，§十三 13.5）

| ID | 场景 | 预期 oracle | 优先级 |
|---|---|---|---|
| UI-ACT-01 | fake immutable source rev0→rev3→旧 rev2/同3晚到 | 首次接受，严格更大接受；同/旧 rev 丢弃不覆盖；每 source 独立 | P0 |
| UI-ACT-02 | epoch E1 rev5 有活跃；reset E2 rev0 空；再 E2 rev1 新项；E1 高rev晚到 | 新 epoch 全量替换并清旧项；旧 epoch 指针/通知永不能覆盖新代；同 epoch旧rev不复活 | P0 |
| UI-ACT-03 | 两 source A/B 交错，unregister B | A/B 各自独立计数；注销清 B 项不伤 A；不稳定 kind 当身份 | P0 |
| UI-ACT-04 | `current()` 无锁读与发布并发；旧共享指针在 epoch 更新后交 UI | UI 线程不等 Manager 锁；旧指针不提交覆盖新状态；同代快照不可变无撕裂 | P0 |
| UI-ACT-05 | notifier 锁外重入/抛异常/高频合并；源只发布终态删除后 dirty | 回调不持 Manager 锁、异常被吞、不重入死锁；dirty 合并不丢终态；下一次 pump 必反映删除 | P0 |
| UI-ACT-06 | snapshot active 项 Running/Queued/Finishing；终态 provider 移除；空 | 只计 snapshot active，不本地造终结状态；状态→标签按映射；空时摘要隐藏，`/tasks` 显示无任务；完成由类型化通知承担 | P0 |
| UI-PRG-01 | progress 字段/标签：phase枚举/Unknown/空，step仅ExecutingTool，iteration 1-based，steps有效/多种无效，tokens -1/0/999/1200/9999；`m_name/currentStep` 含控制符、U+202E双向符、非ASCII中文、41及4000字符 | 冻结词表：状态 Queued→`排队中`、Running→`运行中`、Finishing→`收尾中`；phase Starting→`启动中`、WaitingModel→`等待模型`、ExecutingTool→`执行工具 <currentStep>`、Finalizing→`收尾中`、Unknown/空省略；step只在执行工具显示；turn第N；仅 total>0且0<=completed<=total显示`N/M步`；tokens -1省略，0→`≈0 tok`、999→`≈999 tok`、1200→`≈1.2k tok`、9999→`≈9.9k tok`（十进制截断一位k）；`m_name/currentStep` 必须净化为≤40字符的 ASCII 短标签（截断带省略），不含控制/双向/换行/非ASCII原文；缺失仅显示Running+耗时 | P0 |
| UI-PRG-02 | FakeClock 分别驱动 `m_startedAtMs` 与 `m_lastActivityAtMs`：now=start、now>start、now<start（start 在未来）；lastActivity 在过去/未来/早于start/两次pump倒退；全部进度缺 | elapsed=max(0, now−m_startedAtMs)：now=start→`0s`，正常递增准确，start在未来→clamp `0s` 不出现负值；age 仅当 m_lastActivityAtMs 在 [start, now] 内才显示并随钟增，未来/早于start/倒退一律省略不显示负值；无progress只`运行中·耗时`；任何组合永不出现百分比/ETA/编造总数 | P0 |
| UI-ACT-07 | projector 两 active 子代理+1后台；snapshot变→1完成→0 | 摘要仅active时显示 `子代理 2 · 后台任务 1`等真实分桶计数；每次pump后准确减；全空隐藏；不把todo/完成通知计运行 | P0 |
| UI-ACT-08 | F2展开 active列表、8+项/窄窗；/tasks；空；activity_bar=false；plain；乱序 startedAt/状态混合 | F2展示同一active快照：最多8行、状态 Running 优先再 startedAt 升序（同值保持稳定顺序），超出精确提示 `… 另有 N 项（/tasks）` 且总计数不丢；再次F2关；/tasks输出纯文本同投影只读，无变更计数/取消；空态正确；不打断输入/确认/F12；Ctrl+O与F2独立 | P1 |
| UI-ACT-09 | 完成/取消/失败通知与计数：pump前后；autoWake on/off；重复通知同task终态；resume同Manager cancel+join | 通知恰一次typed SubagentNotice；计数在下一次已发布快照/pump不再Running；不要求同帧；autoWake off仍用户可见，on不双报；resume清active无幽灵，历史通知弱化一次 | P0 |
| UI-ACT-10 | 活动源和通知线程压力：高频进度+取消+Manager析构/reap，observer weak/token晚到 | 只更新终态前；终态后/销毁后晚到不访问悬垂指针/不复活；所有notifier在锁外；UI不冻结；无幽灵计数（重复循环辅证，不随机sleep判竞态） | P0 |
| UI-ACT-11 | 类型化通知 identity/payload/线程：同 task 的 Succeeded/Failed/Cancelled/Interrupted；子线程入队后、pump 前与后；durationMs/诊断截断 | `m_noticeId = taskId + ":" + 终态枚举码`（同任务不同终态可区分、重复同态幂等、不用可变文案拼）；tap 只在线程安全队列入队，仅 UI 泵线程 dequeue 并提交 store，子线程绝不直接改 store；pump 前 store 块数/revision 不变，pump 后恰一个 `SubagentNotice`，状态/耗时/截断正文完整且不超上限；autoWake on/off 均只一次，重复通知不增块 | P0 |

### 2.7 真实后端集成（依赖未满足的标 BLOCKED）

| ID | 内容 | 前置/当前状态 |
|---|---|---|
| UI-SUB-01 | 真 `CLFSubagentManager`+fake/受控 child 实现 `ICLFActivitySource`：启动快照含id/name/Running/start；终态从active消失；真实 task 生命周期不改变 | **BLOCKED**：subagent v3 只读补充（source/observer/tap 具体签名）尚未实施/批准修订；当前无 subagent 实现 |
| UI-SUB-02 | Manager 在终态经类型化 tap 发 `CLFSubagentCompletion`；autoWake on/off、重试/取消、历史恢复均只一个 SubagentNotice；不解析 emitContent | **BLOCKED**：类型化通知 tap 配套修订未实现；需验证 legacy emitContent 同通知被抑制无重 |
| UI-SUB-03 | 子 loop 可选 observer：真实阶段/工具名/轮次/步数/tokens 只读；无信号nullopt；observer不影响取消/结果/落库 | **BLOCKED**：依赖 S1-S4 实现与 subagent 设计只读补充批准；FakeSource不能替代本项 |
| UI-SUB-04 | 真 Manager+真 child 运行中 `/resume`、cancelAllAndJoin、析构、大量进度：无卡帧/无幽灵/无悬垂；进度不写 JSONL | **BLOCKED**：同 SUB-01..03；可与真实交互人工 M-STRESS-01 合并留证 |
| UI-JOB-01 | 未来 BackgroundJob Manager 实现同一 source：真实登记/活跃/终态移除、label/kind/开始/真实阶段；仅显式后台任务计，不重复计子代理工具进程 | **BLOCKED**：B 底座/后台 shell 无活跃计划与实现，字段由 B 设计补齐；不得先用 fake 结论替代 |
| UI-JOB-02 | 后台 job 完成通知/取消/失败/detail，F2/tasks 与真实快照一致 | **BLOCKED**：同上，待 B 设计/实现后细化输入 |

## 三、脚本化端到端（L2，实施后可执行）

| ID | 场景与预期 | 优先级 |
|---|---|---|
| UI-E2E-01 | 受控模型/脚本工具会话：read_file 大文件→rich 紧凑只有摘要无正文；Ctrl+O 看到原文；返回紧凑不重复；legacy 旧路径不受影响 | P0 |
| UI-E2E-02 | execute_command 成功/失败/白名单exit1/超时脚本：默认画面失败首因可见、成功只摘要、白名单不被判错；详情完整受上限 | P0 |
| UI-E2E-03 | edit/write 临时文件产生 diff：小diff卡全显、大diff阈值折叠、不计context、多文件60预算、空/新建；不篡改实际文件 | P0 |
| UI-E2E-04 | 受控模型脚本先失败重试再成功；以及重试耗尽：普通记录无瞬时错误刷屏、最终恰一失败、流式文本无重复 | P1 |
| UI-E2E-05 | fake ActivitySource注入真实 projector/TUI adapter + fake clock：从无→两个运行→终态移除→零；F2/tasks一致；不写会话/历史；/resume清空 | P1 |
| UI-E2E-06 | `--plain`/`--no-color`/窄终端脚本输出：安全文本、无原始控制序列、不超宽、`/tasks`可读；不改最终模型输出 | P1 |

## 四、人工视觉/UX 复核（必须记录，不替代自动断言）

以下不能用 golden 判 PASS/FAIL；每项按 §六模板留证。可由用户/指定评审人执行；需第二人时在记录中签名。

| ID | 复核问题 | 建议场景/步骤 | 通过标准 | 签认 |
|---|---|---|---|---|
| UI-M-UX-01 | 默认 L0 是否比旧版更易扫读且信息足够 | 同一真实长会话：连续多次 read/search、长 stdout、测试失败、大 diff、最终回答；并排旧/新 | 用户/评审人确认：回答不被工具正文淹没，摘要可定位问题，失败无需展开即可判断；若认为读正文默认收起不可接受，记 INCONCLUSIVE/FAIL交回设计调阈值，不能自动改判 | 必填 |
| UI-M-UX-02 | 角色/层级/颜色/无色可读性 | 深/浅色、color auto/never、正常/无色终端看用户/助手/工具/成功/失败/diff/通知 | 不仅靠颜色即可区分；对比清楚、不过度装饰、无错位/残留 | 必填 |
| UI-M-UX-03 | Ctrl+O 详情是否适合审计、切回是否自然 | 流式中按 Ctrl+O 查看完整工具 input/output/长diff/重复；滚到中间再切回；再打开 | 详情可读、滚动/复制正常；不闪屏/不跳丢；回紧凑保持锚定块不重复；再次打开位置行为符合设计 | 必填 |
| UI-M-UX-04 | verbose/detail 隐私实际复核 | rich 下运行 `computer_type_text` 含唯一 canary、写含敏感内容的插件参数、确认弹窗；检查画面、回滚、复制文本；另跑普通工具确认 detail 可用 | 画面/日志/复制均无 canary/密钥/正文泄漏；CUA 仅安全摘要且 F12/确认正常；普通工具详情丰富可用 | P0 必填，建议双人 |
| UI-M-UX-05 | 实机终端按键/IME 兼容 | Windows Terminal、ConPTY/CLion内嵌终端、默认控制台各真实 TTY；运行中/确认/拖选/IME/粘贴时发 F2、Ctrl+O、F12、Ctrl+T/R、Esc | 按键实际送达且语义同设计；F12始终急停；IME/粘贴不被破坏；若终端截获某键记录为环境限制/FAIL并提替代入口（/tasks等） | 必填 |
| UI-M-UX-06 | 窄窗/调整大小/长期运行残留 | 实际终端 20/40/80/120 列及拖动resize，CJK/emoji/长行/流式/活动条出现消失 | 不溢出/不撕裂/不残影/不闪眼；内容仍能辨状态与失败；字符齐全 | 建议（不阻断首版） |
| UI-M-UX-07 | 真实后台/子代理并发压力与用户体验 | **BLOCKED 待真实后端**：多个子代理/后台任务运行、取消/完成/重试、`/resume`、`/exit`、F12、长输出下切 Ctrl+O/F2 | UI 流畅无明显卡帧，计数真实收敛无幽灵，通知一次，退出/取消不崩；截图+一段录制/帧时间可选 | BLOCKED，真实后端到位后必做 |
| UI-M-UX-08 | 新文案/快捷键/帮助可发现性 | 看 Tips、帮助、`/tasks` 空/非空、新图标和ASCII fallback | 用户能发现 F2/Ctrl+O 和 `/tasks`；文案不误导；图标缺字形时 ASCII/文字仍可读 | 建议（不阻断首版） |

## 五、门禁、覆盖与通过判定

- **V0/V1 自动门槛**：CFG/VIEW/ID/TR/DIF/DET/REN/E2E 的 P0、P1 全部 PASS；P2 边界缺陷可有明确记录但不阻断首版，安全/隐私/数据错报一律 P0 不可豁免。
- **V2a/V3 确定性门槛**：ACT/PRG 在 fake clock/source 全部通过只证明合同/UI；**真实 subagent/后台的 SUB/JOB/M-UX-07 未通过前，不得对外宣称“活动进度/真实后台计数已通过”**。依赖后补测试须分别报告 BLOCKED/PASS，不用 fake PASS 替代。
- **人工放行**：UI-M-UX-01/02/03/04/05（以及真实后端到位后的07）必须有实际终端证据与评审签认；FAIL/INCONCLUSIVE 不得签 PASS。P0 隐私/安全人工 FAIL 直接阻断。UI-M-UX-06/08 为建议项（不阻断首版），仍记录证据与偏差，不改变上列必需人工门槛。
- **范围追踪**：设计 §十三 13.1→VIEW；13.2→DIF；13.3→ID；13.4→TR；13.5→ACT/PRG；13.6→SUB通知；13.7→CFG/DET/REN/人工；13.8 V1b 归并**不在本测试门槛**（待另行设计）；V4/外部 JSON 不在本轮。
- **未执行事实**：截至 2026-12-15 本文件所有自动/人工项均未执行；无实测结论。

## 六、人工复核记录模板（每人每项复制一份，未执行勿预填 PASS）

| 字段 | 记录 |
|---|---|
| 用例 ID | UI-M-UX-__ |
| 结论 | NOT RUN / PASS / FAIL / INCONCLUSIVE / BLOCKED（圈一） |
| 评审人 / 第二复核人 | 姓名或角色；有争议/隐私项须第二人 |
| 日期 / 构建版本 / commit | 实际执行时间；Debug/Release、版本号、短哈希 |
| OS / 终端类型版本 | 例 Windows 11、Windows Terminal 版本、CLion 内嵌、ConPTY、控制台；不可只写“本机” |
| 字体 / 主题 / DPI / 真实列×行 | 等宽字体、深/浅、字号/缩放、实测 cols×rows（不是窗口像素猜） |
| 运行配置与环境 | `render_mode/color/verbose/activity_bar`、是否 `NO_COLOR`、CLI flags、模型（脱敏）、工具/插件版本 |
| 固定夹具 / 操作脚本 | 输入事件/命令/文件/测试路径、fixture 版本；若真实模型会话附脱敏消息序列；能重复执行 |
| 步骤与实际观察 | 逐步：在运行中/终态/切详情/切回/窄窗/无色/确认出现时看到什么；不能只贴最终一帧 |
| 预期对照 | 对照 §四通过标准与设计条款；失败写 expected vs actual、复现概率/related 自动用例/缺陷链接 |
| 证据 | 原始截图/录制/纯文本终端抓取路径（脱敏、标对应步骤与宽高、非拼接）；复制文本内容/哈希；UI/日志已去掉密钥/canary |
| 签认 | 评审人签名/时间；INCONCLUSIVE 原因与再次复核计划；BLOCKED 的依赖/负责人/重评条件 |

空白执行表：

| 用例 ID | 结论 | 证据路径/哈希 | 评审人/日期 | 备注（失败/FI/依赖） |
|---|---|---|---|---|
|  |  |  |  |  |

## 七、空白测试执行报告

| 套件 | 计划数 | 已执行 PASS | FAIL | BLOCKED | NOT RUN | 备注 |
|---|---:|---:|---:|---:|---:|---|
| CFG | 10 | 0 | 0 | 0 | 10 | 当前全部未执行 |
| VIEW | 16 | 0 | 0 | 0 | 16 | 当前全部未执行 |
| ID/TR | 13 | 0 | 0 | 0 | 13 | 当前全部未执行 |
| DIF | 7 | 0 | 0 | 0 | 7 | 当前全部未执行 |
| DET/SAN/REN | 11 | 0 | 0 | 0 | 11 | 当前全部未执行 |
| ACT/PRG | 13 | 0 | 0 | 0 | 13 | V2a/V3 确定性；实际未实现/未执行 |
| SUB/JOB 集成 | 6 | 0 | 0 | 6 | 0 | 真实后端依赖缺失，BLOCKED |
| 脚本端到端 E2E | 6 | 0 | 0 | 0 | 6 | 待实现后执行 |
| 人工 UI-M | 8 | 0 | 0 | 1 | 7 | M-UX-07 依赖未满足 BLOCKED；其余 NOT RUN |

- **实测结论**：未执行，无 PASS/FAIL；不得引用本模板数字当结果。
- **运行环境记录**（执行时填）：OS/终端/构建/commit/执行人/日期；证据索引。
- **失败/偏差清单**：ID、期望、实际、最小复现、证据、严重级别、修复/回归状态。
- **BLOCKED 清单**：真实 subagent source/typed notice/observer、后台 B 设计/实现、真实 TTY 人工安排；解锁条件重评。
- **放行签认（待实际执行后填）**：自动报告链接、人工签认清单、遗留 P2/阻塞项、最终结论（未执行前空白）。

## 八、批准前复核处置（2026-12-15）

用户授权复核后批准。独立评审未发现 BLOCKER；已回写的高优先/中优先缺口如下（全部仍为 NOT RUN/BLOCKED，无 PASS）：

- **确认前安全提示**：UI-VIEW-09 增加合成 typed `m_warnings[]`+确认原因与旧 `warningText` 兼容夹具，断言 handler 执行前确认 UI 显示净化原文、拒绝零执行并保留 blocked/reason/warning、允许后结果仍保留；不从 stdout 猜警告。
- **outcome 不由工具名/退出码推断**：新增 UI-VIEW-16 表驱动六 `m_outcome` × 工具/退出码（含 grep exit1 Success 与 Failure、非 CUA 的 DispatchedUnverified/Partial），逐字固定符号/文案/ASCII fallback/no-exit-code。UI-VIEW-01 补 `m_durationMs` 只含 handler 耗时的假时钟断言。
- **verbose 上限**：UI-DET-07 补 256KiB/块、8MiB/store、淘汰最旧、截断标记、copyText 仅保留字节；**隐私**：UI-VIEW-13 增补截图内文字/base64 哨兵永不进任何视图/详情/复制，UI-PRG-01 要求 `m_name/currentStep` 净化为≤40 ASCII 短标签。
- **Activity/通知身份与线程**：UI-ACT-08 固定最多8行、Running优先+startedAt、溢出提示原文；新增 UI-ACT-11 断言 `m_noticeId=taskId+":"+终态枚举码`、typed payload/耗时/截断、只由 UI 泵线程 dequeue/提交、子线程不改 store。UI-PRG-01/02 冻结状态/phase/token 文案与 `m_startedAtMs/m_lastActivityAtMs` 逐字段时钟边界。
- **Diff/净化确定性**：UI-DIF-03 改为按单文件折叠后的可渲染改动行计全局60（24+24+11/12/13→59/60/61；C=50仅贡献18；18+24+仅前18入预算=60+提示）；UI-DIF-04 补后端 200行/3000行/500KB 截断触发；UI-DET-09 固定 CRLF/CR、TAB 4列、`\xHH`/`\uXXXX`、U+FFFD/零宽/不可测宽精确字节；UI-TR-04 改为断言 view store 内容 revision 并覆盖 ASCII spinner。
- **人工门槛**：UI-M-UX-06/08 明确为建议项（不阻断首版），与 §五放行表一致。计划数同步：CFG10、VIEW16、ID/TR13、DIF7、DET/SAN/REN11、ACT/PRG13、SUB/JOB6、E2E6、人工8；合计 **90**（7 BLOCKED、83 NOT RUN、0 PASS/FAIL）。
