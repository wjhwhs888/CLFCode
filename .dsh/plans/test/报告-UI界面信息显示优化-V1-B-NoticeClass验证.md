# UI 界面信息显示优化 — V1-B TurnError 类型化分类 / 瞬态槽 / FinalError 去重验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `4747a1d`（V0/V1-A/V1-B 前几批已入库）
- **依据**：设计 v1.2 §13.4（`CLFNoticeClass ∈ {TransientStatus, FinalError, HistoryNotice}`、瞬态只进状态槽、耗尽/不可恢复才落 FinalError）；测试 v1.0 UI-TR-01..03 的投影层
- **状态**：**TurnError 类型化分类字段已由 AgentLoop 填充，Projector 的瞬态/FinalError 投影与去重已实现并通过新增自动化；非 V1 阶段验收，界面输出未变。** 未执行项不写成 PASS。

## 一、实现

### 1. 后端：AgentLoop 给 TurnError 填 `CLFNoticeClass`（不按文案猜）
- `CLFAgentLoop::emitTurnError(text, isErrorChannel, noticeClass)` 新增必填分类参数，写入 `ev.m_noticeClass`（`CLFEvents.hpp` 已有字段，V1-B ToolFacts 批次加入）。
- 5 个调用点分类（仅元数据，不改既有重试/流/落库策略）：
  - 异常重试（`✗ Exception ... retry n/max`）→ **TransientStatus**
  - 图片请求被拒、剥图重试一次提示 → **TransientStatus**
  - HTTP 可重试错误等待（`⚠ ... retry n/max`）→ **TransientStatus**
  - 流内错误 `Stream error: ...`（随后返错走 TurnFailed）→ **FinalError**
  - 致命 HTTP 错误（`isFatalHttpError`，随后返错走 TurnFailed）→ **FinalError**
- 重试耗尽时最后一次 `handleHttpError` 只 emitStatus(Error) 后返回，由调用方 `emitTurnFailed`；最终错误块仍会由 TurnFailed 产生（无重复）。

### 2. `CLFUiProjector` 新增 `onTurnError`
- `CLFNoticeClass::None` / `HistoryNotice` / 空文本 → 不产出事件（旧事件/历史不造瞬态/错误块）。
- `TransientStatus` → 恰一条 `CLFViewEventKind::TransientStatus`：`m_revision` 递增；`m_text` 经 `CLFViewText::sanitizeUntrusted` 并折叠为**单行**（去首尾空白，内部换行/连续空白折一个空格）；`m_tone=Warning`；无块载荷、不建块、不改 Store 内容 revision。Store 在下一个被接受的块变更/成功 final/FinalError 时清槽。
- `FinalError` → 一个 `error:<turnId>` 终态块：Error/Failed、标题 `✗ <首行截断>`、净化文本按行 Error tone；事件种类 FinalError。
- **去重**：新增 `m_errorBlockEmitted`（TurnStarted/syncTurn/reset 清）。FinalError TurnError 已落 `error:<turnId>` 后，随后同一回合的 `TurnFailed` 不再产第二个 error 块，只负责把未定稿 assistant 流式块收敛为 Failed；无部分输出时 TurnFailed 返回空。若没有先行 FinalError（例如重试耗尽路径），TurnFailed 仍正常落唯一 error 块。
- `m_assistantFinalized` 仍由 TurnFinished/Interrupted/TurnFailed 控制；FinalError TurnError 不冻结 assistant 流（后续 TurnFailed 才能收敛部分文本）。
- 其他事件的投影与 Tool facts 批次不变。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0（AgentLoop、Projector、相关 qa 重编译；新测试局部变量重命名消 C4459 告警） |
| 投影器（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 9 tests / 329 asserts**，exit 0（原 8/282） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **77/77 passed，22.63s**（本次运行；上一批 11.97s），exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增用例（`qa_CLFUiProjector`）：
- 重试等待 TransientStatus（文本带前后换行/多空格+ESC）：只产生一条 TransientStatus；单行净化；Store 块数/内容 revision 不变、瞬态槽=净化文本/Warning；随后 TurnFinished 成功 → Store 清槽、只留成功块、revision 正常递增。
- 部分输出后 FinalError TurnError（含 ESC 注入）→ 一个 `error:t2` Error/Failed 块且净化；随后 TurnFailed 只产出 assistant Failed 收敛事件（不再发第二个 error），Store 总块数=user+failed partial assistant+1 error，revision 按实际接受事件递增；重复 TurnFailed 为空。
- 无部分输出的致命 FinalError TurnError → error 块；TurnFailed 返回空且 revision 不增（单 error 块）。
- 未分类 None / HistoryNotice TurnError 不投影、revision 0。

## 三、未做 / 偏差（不宣称）

- **后端分类未新增真实重试流的逐值实抓断言**：`emitTurnError` 分类参数为编译期必填，5 处调用点已逐一更新；新增自动断言主要在 Projector 合成事件层。现有 AgentLoop/HTTP retry 全量回归通过，但“真实 429/5xx/异常重试事件 m_noticeClass 值”留待后续 L2 集成或人工复核补齐。
- 未实现工具专属统计/Diff facts/typed warnings/safeInput（仍为 V1-B ToolFacts 报告列出的缺口）；`m_factsComplete` 仍 false。
- 未做类型化 subagent/background notice 注入、Activity/PRG、详情/verbose、renderer；**未接 Repl，界面输出没有变化**。
- UI-TR 的正式整条不记 PASS；90 项正式测试未整体回填；无人工 M 项。
- 重试 exhaustion 最终错误文本由 TurnFailed 提供；若先有 FinalError TurnError（如致命 HTTP / Stream error），最终 error 块保留先到的错误文本，后续 TurnFailed 不覆盖（避免重复块）。如需以后统一文案可在设计确认后调整。

## 四、下一步

继续 V1-B：补齐工具专属事实（read/search/list/web/execute stats、DiffCard 24-12-6-60、typed warnings、safeInput 脱敏/详情上限），并让 projector 输出正式 compact 摘要/失败首因；随后进入 V1-C Renderer 接线让 UI 真正显示。
