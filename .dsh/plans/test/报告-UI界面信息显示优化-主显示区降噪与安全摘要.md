# UI 界面信息显示优化 — 主显示区降噪与安全摘要（延长后首批，Round81/用户重点：内容丰富度与降噪）

- **日期**：2026-12-16；v0.13.1；起始 `36ec549` docs/`9f5beb6` code。
- **用户续做指令**：“延长，恢复目标继续，重点解决界面的信息显示，尤其是主显示区的内容丰富度与降噪”。Goal原blocked round-limit，用户明确授权edit max80→120 rev9、resume rev10 active，objective追加当前重点。按已批准设计§3.2/§3.5/§13：默认compact降噪、Ctrl+O/verbose按需保留丰富度；未知工具不dump整段JSON、子agent只露安全短标签。
- **结论**：本轮实际生产增强2项——①成功的低信号内部簿记(todo_write/compress_context)默认compact主显示区隐藏，失败/取消/异常仍显示，Ctrl+O详细与verbose仍可审计；②工具卡safeTarget不再把subagent prompt/整段JSON或未知工具对象塞入标题，只取description等安全单行短标量。真机确认默认主显示区更安静、待办业务面板仍在、Ctrl+O仍看到簿记、真实subagent标题变成短标签。整体目标仍未完成。

## 一、生产改动
### 1.1 低信号成功簿记降噪（默认隐藏，详细不丢）
- `CLFView/CLFViewTypes.hpp` `CLFViewBlock`追加 `bool m_compactHidden=false`（只追加；普通块/旧块默认false）。
- `CLFView/CLFUiProjector.cpp`：
  - `isQuietBookkeepingTool(name)`白名单仅 `todo_write`、`compress_context`（§3.2内部簿记）。
  - onToolStarted：这些工具块标 `m_compactHidden=true`（运行中不占主记录区，但仍进入Store，Ctrl+O/verbose可见）。
  - onToolFinished：仅 `status==Ok` 时保持true；失败/取消/部分/不确定等一律false（错误首行/诊断必显）。旧事件无typed outcome由既有status fallback决定。
- `CLFTUI/CLFViewStore.cpp` `sameBlock`纳入 `m_compactHidden`：Running(hidden=true)→Ok保持或→Failed变false能正确替换终态。
- `CLFTUI/CLFViewRenderer.cpp`：default分支 `if(m_compactHidden && !m_detailed && !m_verbose) break;`——只影响默认紧凑主显示；Ctrl+O详细/verbose调试完整显示。不是删除块，不改变todo面板/业务状态/模型输出/会话。
- 边界：其它普通工具（包括read_file等）不隐藏；`todo_write`/`compress_context` 运行中/成功安静，异常必显；Ctrl+O细节仍为handler原始内容（可审计但未美化）。

### 1.2 safeTarget安全短标量（主显示标题降噪/不泄prompt）
- `CLFCore/CLFToolExecutor.cpp` UI元数据路径 `makeInvocationMeta`改用 `makeInvocationSafeTarget(call,keyParam,isCua)`：
  - CUA沿用已有专用安全摘要，不动。
  - `subagent`：只解析 `description`，净化ASCII控制/空白为单行并限制55字节（UTF8安全）；**prompt绝不进入safeTarget/标题**；无description仅工具名。
  - `todo_write`/`compress_context`：safeTarget空（不把todos数组等原始JSON搬标题）。
  - 其它工具：保留既有keyParam（path/command/url/pattern/message等）；若keyParam实际是整段args JSON截断回退（比较去掉“...”后的原文前缀，防UTF8截断边界误判；命令正文以'{'开头不误伤），只从安全语义单标量 `description,title,question,file_path,query,target,name` 取首个可用值，无合适则省略；不再dump `{"payload":...}`/Options数组。
  - 非JSON args的unknown沿用旧兼容；subagent一律不露原文。旧legacy header路径pc.keyParam未改（新view使用元数据）；旧会话事件无invocation meta仍可按旧m_argsPreview回退（兼容有旧噪声可能，不冒充新路径）。
- 仅展示元数据变化，不改工具参数/结果/模型上下文/调度。真正目录/搜索字段facts之前已交付。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFViewRenderer.exe`（新增降噪/详细保留/失败必显测试） | **11 tests / 200 asserts PASS**（原10/180；+1/+20） |
| `qa_CLFToolExecutor.exe`（新增safeTarget测试） | **18 tests / 262 asserts PASS**（原17/249；+1/+13） |
| `qa_CLFViewStore.exe` / `qa_CLFUiProjector.exe` | 13 tests/249 asserts PASS；17/491 asserts PASS（无回归） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.77s** exit0 |
| `CLFCode.exe --version` | v0.13.1 exit0 |

关键断言：
- Renderer真实投影todo_write：运行中m_compactHidden=true；compact空；detailed/verbose含工具名。Success仍hidden且compact空，Ctrl+O审计含`✓ todo_write`与保留详细原文。compress_context启动安静、Failure终态hidden=false，compact实际显示`✗ compress_context`+`boom-diagnostic`。普通read_file成功不隐藏。
- ToolExecutor真实metadata捕获：subagent args description=`检查 日志\n第二行`、prompt=`TOP_SECRET_PROMPT_DO_NOT_SHOW`→Started/Finished safeTarget=`检查 日志 第二行`，无SECRET；仅prompt无description→空；ask_user_question带options长JSON→仅`要继续吗？`；mystery_plugin payload/options→空；execute_command脚本块以`{`开头仍保留含`Write-Output hi`；todo_write/compress_context→空。

## 三、真实rich主显示区 smoke38（开发者非正式）
默认rich/NO_COLOR/verbose off/autoWake on，local deepseek-flash，无临时配置。
1. 真实模型调用一次todo_write（2事项）→默认主显示区只显示用户请求+最终答复“主显示区应安静。”等正文，**未见todo_write工具行或todos JSON**；底部待办面板实际仍显示`任务清单 0/2`与两事项。`default-todo-bookkeeping-hidden.png`。
2. Ctrl+O切全局详细：实际出现`[OK] todo_write`及handler JSON（成功簿记数据仍可审计）；再Ctrl+O回紧凑正常。`ctrl-o-detailed-bookkeeping-auditable.png`。
3. 真实父只调一次subagent（name labelcheck，description `检查展示降噪`，子代echo LABEL_OK总结）：默认主显示卡实际 **`[OK] subagent 检查展示降噪`**，不再出现旧smoke那种`[OK] subagent {"description":...,"prompt":...`原始JSON/prompt；完成typed `[OK] 子任务结果 · 检查展示降噪 · 完成 · 1s · 7894 tok`+结果正文，父解释；`/exit`正常回PowerShell、窗口关、进程0。`subagent-safe-label-no-raw-json.png`。
- 证据 `testCLFCode/ui_test/results/rich-display-noise-smoke-20261216/`（README+3png）。

## 四、边界/后续降噪方向
- 真机只验证todo_write成功默认隐藏/Ctrl+O可见与subagent description标题；compress_context成功同规则、失败/取消/不确定必显、缺description不露prompt、unknown JSON省略仅自动。
- 详细transcript todo_write仍是原始handler JSON审计原文；可后续做详细视图专属人话结构化todos而不改原数据。默认主显示仍显示模型thinking一行（Ctrl+T设计）以及typed通知正文+父autoWake解释可能有语义重复（模型自造措辞，非本轮UI范围；勿隐藏真实结果）。
- 本轮只是主显示内容显示持续改进首批；完整DiffCard/锚定/plain等旧缺口与正式UI-M/golden/90项回填仍未完成，不写阶段PASS或整体complete。
