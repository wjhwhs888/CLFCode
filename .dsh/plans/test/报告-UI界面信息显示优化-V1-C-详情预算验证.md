# UI 界面信息显示优化 — V1-C 详情保留预算（256KiB/块、8MiB/store）验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `08e945e`（V1-C ui.verbose + 颜色映射）
- **依据**：设计 v1.2 §13.7/§八/§3.3（详情 `CLFViewStore` 保留上限 256KiB/块、8MiB/store、超出淘汰最旧、截断标记；`copyText` 仅保留实际留存干净文本）；测试 v1.0 UI-DET-07 的 Store 层预算部分
- **状态**：**详情保留预算已在 `CLFViewStore` 实现并通过新增自动测试；范围限于 ToolInvocation 的 `copyText` 详情文本，非完整详情视图/阶段验收。**

## 一、实现

- `CLFViewTypes.hpp` `CLFViewBlock` 末尾追加：
  - `bool m_detailTruncated=false`；`std::string m_detailTruncateReason`（"单块上限" / "显示上限"；空=未截断）。`copyText` 仍只保留实际留存的干净文本，不含装饰/截断标记。
- `CLFViewStore`：
  - 新增 `enforceDetailBudget()`（`insertNew`/`replaceActive` 接受内容变化后调用）。
  - **单块**：`m_kind==ToolInvocation` 且 `m_copyText.size()>CLFUiLimits::kDetailMaxBytesPerBlock`（256KiB）→ `CLFTextUtil::utf8SafeHead(...,256KiB,"")` 截到 UTF-8 边界，置 `m_detailTruncated=true`、reason=`单块上限`；摘要（title/lines）不动。
  - **全 store**：仅统计 `ToolInvocation` 的 `copyText` 字节；> `kDetailMaxBytesPerStore`（8MiB）→ 从最旧块开始清空其 `copyText`（保留标题/摘要/块顺序），累计回预算内，置 `m_detailTruncated=true`、reason=`显示上限`。
  - `sameBlock` 比较纳入两个新字段；被约束修改发生在 apply 接受的内容变化内，不额外新增/丢失块身份。
- `CLFViewRenderer`：`detailed || verbose` 时若 `block.m_detailTruncated` → 追加缩进 Muted 行 `… 详情已截断（后端/显示上限）`（硬换行同 copyText；compact 不显示）。
- 说明/偏差：当前只对 `ToolInvocation` 计入预算（后续 FileExcerpt/DiffCard 等详情块需扩展）；Assistant/User 的正文 `copyText/lines` 不受此预算（不是“详情”）；Error 块正文不受；尚未做后端已有 detail 截断标记区分。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| Store（扩写） | `.\bin\Debug\qa_CLFViewStore.exe` | **PASS — 12 tests / 224 asserts**，exit 0（原 11/172） |
| Renderer（扩写） | `.\bin\Debug\qa_CLFViewRenderer.exe` | **PASS — 7 tests / 101 asserts**，exit 0（原 6/96） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **79/79 passed，11.96s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增断言：
- 单块：`copyText` = 256KiB−1 个 'A' + "中TAIL" → 截断后 size≤256KiB、`isValidUtf8==true`（UTF-8 边界安全，不劈汉字）、`m_detailTruncated==true`、reason=`单块上限`、尾部 TAIL 不存在、title 仍保留。
- 全 store：33 个 ToolInvocation 各 256KiB（前 32 个恰为 8MiB）→ 第 33 个触发最旧淘汰：仅 c0 的 `copyText` 清空、truncated reason=`显示上限`、title 保留；c1/c32 仍完整未标记；总字节≤8MiB；块数 33；revision 33（一次/块，无额外 revision）；被约束后重复同终态仍幂等 false。
- Renderer：detailTruncated 块 compact 无标记；detailed 显示 `  retained detail` 与 `  … 详情已截断（后端/显示上限）`（Muted）；verbose 也显示标记。

## 三、未做 / 偏差（不宣称）

- **无真实 TTY 冒烟**（预算行为为纯 Store/Renderer 自动测试；构造 8MiB 详情窗口意义有限）；截断标记只在 synthetic block 测过，未用真实 256KiB 工具输出端到端跑 UI。
- 预算范围只覆盖 ToolInvocation.copyText；未覆盖未来 FileExcerpt/DiffCard/CommandOutput 等；未区分“后端截断”与“显示上限”原因文本（标记统一显示后端/显示上限，内部 reason 区分）。
- **未实现**：详情 content 的美化分区（安全 input/stdout/stderr/diff）、`copyText` 专用剪贴板复制（当前拖选复制的是显示文本含缩进/标记）、滚动锚定/compact↔detailed 位置保持、按需只渲染可见窗口（目前仍整份 store 重渲染）。
- `m_factsComplete` 仍 false；search/list/web stats、write diff facts、typed warnings、safeInput 未做；plain renderer/非 TTY 未接；DiffCard 24-12-6-60、Activity/PRG、通知类型化未做。
- 无正式 UI-DET-07 整条/阶段 PASS；90 项正式测试未整体回填；无人工 UI-M 签认。

## 四、下一步

详情内容正式分区/复制/锚定；plain renderer 与非 TTY；DiffCard 24-12-6-60 与 Activity；其余工具 facts；正式自动化与人工签认。
