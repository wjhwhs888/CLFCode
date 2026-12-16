# UI 界面信息显示优化 — V1-A ViewStore 验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1，起始提交 `a141d19`（V0 基础其后；本批仅纯内存 Store，尚未接渲染/真实事件）
- **依据**：设计 v1.2 §2.1/§13.3/§13.4；测试 v1.0 §2.3 UI-ID-01..07、UI-TR-01..04 的 Store 层 oracle
- **状态**：**V1-A `CLFViewStore` 纯内存状态机已实现并通过新增自动化；非 V1 阶段验收，界面输出未变。** 未执行项不写成 PASS。

## 一、实现

- **`src/CLFTUI/CLFViewStore.hpp/.cpp`（新，设计 §2.1 归属 CLFTUI）**：只消费 `CLFView/CLFViewTypes.hpp` 的类型化 `CLFViewEvent`/`CLFViewBlock`，无 FTXUI、无 core/Manager 访问、无 I/O/日志、单线程（UI 泵线程）：
  - 身份键 `(m_turnId, m_blockId)` + 索引；块列表保持首次插入顺序（打开的先后顺序），更新/收敛就地替换不移动顺序。
  - `BlockOpened`：无同键建块；重复 Started 忽略（不替换已存在块）。
  - `BlockUpdated`：仅更新已存在且非终态的块；未知 ID 不建幽灵块；更新成终态同样冻结。
  - `BlockClosed`：已有活跃块就地终态；无 Started 时直接建终态块；已终态后忽略任何 Updated/第二次 Closed（含相反终态）。
  - 内容幂等：相同块的重复更新/终态不推进 `revision()`、不改内容；`revision()` 仅在内容被接受改变时递增（与持久 history revision 无关）。
  - `AssistantDelta`：仅作用于同身份 Assistant 流式块；追加到 `m_copyText` 并同步单行 `m_lines`；终态后 delta 忽略；最终 `BlockClosed` 用完整 final 块**替换**（不追加第二份），重复/冲突 final 不覆盖已接受结果。
  - `TransientStatus`：只写独立瞬态槽（`transientStatus()`/`transientTone()`），不建块、不改 `revision()`；空文本清槽；任何被接受的块内容变化清槽。`FinalError`：清槽，归一为 `Error/Failed` 终态块；同 key 重复忽略，瞬态+FinalError 只产生一个块。
  - `reset()`：清块/索引/内容 revision/瞬态；`findBlock(turnId,blockId)` 只读查询。
- `src/CMakeLists.txt`：`clf_tui` 增加源 `CLFTUI/CLFViewStore.cpp`；`src/test/CMakeLists.txt`：新增 `qa_CLFViewStore`（链接 `clf_tui`）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0；`CLFViewStore.cpp`、`qa_CLFViewStore`、`CLFCode.exe` 均生成 |
| 新 Store 测试 | `.\bin\Debug\qa_CLFViewStore.exe` | **PASS — 10 tests / 152 asserts**，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **75/75 passed，11.84s**，exit 0（原 74 + 新 1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFViewStore` 覆盖（每条均实际断言）：
- **UI-ID-01** Started→Finished 同 turn 就地收敛，工具卡数=1，顺序/标题/tone 更新。
- **UI-ID-02** 同态重复 Closed、重复 Started 幂等：块数/顺序/内容/revision 不变。
- **UI-ID-03** 终态后迟到 Updated、相反终态 Closed 忽略；未知 ID Updated 不建幽灵块。
- **UI-ID-04** Closed 无 Started 直接终态块；Started 后仅 Updated 保持 Running，明确 Cancelled 才关闭。
- **UI-ID-05** 两并行工具反序完成分别收敛、顺序=开始顺序、不串内容。
- **UI-ID-06** 同 callId 不同 turnId 两卡独立。
- **UI-ID-07** assistant 流式 delta 同块追加、final 替换全文、重复/冲突 final 与终态后 delta 被忽略、无 delta 直接 final 可行。
- **UI-TR-01/02/03** 多次瞬态只入槽不改内容 revision；成功后清槽只留成功块；重试耗尽仅一个 FinalError；重复 FinalError 幂等。
- **UI-TR-04（Store 部分）** 相同内容 Updated 不推进内容 revision；实际变化才推进。
- `reset()` 清空并可从 revision 1 重新开始。

## 三、明确未做 / 与正式测试方案的关系

- 本批只实现 **Store 层**；`CLFViewStore` 尚未被 `CLFRepl`/现有 TUI 消费，**没有实际渲染/界面变化**；UI-ID/TR 的其余部分（真实事件/投影、渲染快照、流式 UI、spinner 帧、Ctrl+O 详情、连接取消等）仍 **NOT RUN**，不将整条 UI-ID/TR 记为正式 PASS。
- 未实现 projector 的领域事件→`CLFViewEvent` 映射、后端工具 outcome/invocation/duration/diff facts、rich/plain renderer、`Ctrl+O`/verbose、净化/宽度、Diff、Detail 上限、Activity/PRG、SUB/JOB、E2E、人工 M 项。
- `CLFViewStore` 尚未实现 detail 保留预算（256KiB/块、8MiB/store）、transient 与具体渲染状态行合并、异步线程安全队列等；按后续批次补。
- UI-CFG 等 V0 基础报告仍为 `.dsh/plans/test/报告-UI界面信息显示优化-V0基础验证.md`；90 项正式执行表未整体回填。

## 四、下一步

1. V1-B：`CLFViewText` 净化/宽度/截断与 `CLFUiProjector` 域事件投影（先 Tool 通用/助手/通知块身份与终态）。
2. V1-C：后端 `CLFToolOutcomeMeta`/invocation/duration/diff facts 只追加；ToolExecutor 填充；随后 `CLFViewStore`/renderer 接入 Repl、`Ctrl+O`/verbose、DiffCard 与单元/golden 测试。
