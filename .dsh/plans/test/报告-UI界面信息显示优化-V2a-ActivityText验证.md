# UI 界面信息显示优化 — V2a Activity 展示词表/短标签/耗时纯函数验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `f47d525`（V2a Activity 合同 + Hub）
- **依据**：设计 v1.2 §13.5 Progress 修订/冻结词表；测试 v1.0 UI-PRG-01/02 的纯格式化部分、UI-ACT-06/07 的文本部分
- **状态**：**`CLFActivityText` 纯函数已实现并通过新增自动测试；未接 ActivityBar/F2//tasks/真实 ActivitySource，不宣称 UI-PRG 整条或 V2/V3 阶段验收。**

## 一、实现（`src/CLFView/CLFActivityText.hpp/.cpp`，clf_view 纯函数）
- `activityStatusLabel`：Queued→`排队中`、Running→`运行中`、Finishing→`收尾中`。
- `normalizeActivityShortLabel(raw,maxChars=40)`：
  - 先 `CLFEncoding::sanitizeUtf8`；逐码点保留 ASCII 可打印 0x20–0x7E；空白/`\t\r\n`折叠为单空格并 trim；控制/双向/非 ASCII 原文每个码点→`?`；全结果 ASCII。
  - 超 `maxChars`：有空间时前 `maxChars-3` + ASCII `...`；`maxChars<=3` 纯截断；`maxChars<=0` 空。
- `formatActivityPhaseLabel(progress)`：Unknown→空；Starting→`启动中`；WaitingModel→`等待模型`；Finalizing→`收尾中`；ExecutingTool→`执行工具 <sanitized step>`（step 空则 `执行工具`；step ≤40 ASCII）。
- `formatActivityIteration`：仅 ≥1→`第 N 轮`；否则空。
- `formatActivitySteps`：仅 total>0 && completed≥0 && completed≤total→`N/M 步`；否则空。
- `formatActivityTokens`：-1→空；<1000→`≈N tok`；≥1000 十进制截断一位 k → `≈X.Yk tok`（不四舍五入）。
- `formatActivityElapsed(now,start)`：start/now 负→空；否则 `max(0,now-start)` 向下取整秒→`Ns`（start 在未来 clamp `0s`）。
- `activityAgeMs(now,start,last)`：仅三者有效且 `last∈[start,now]` 返回非负毫秒，否则 nullopt；`formatActivityAge`→`最近活动 Ns 前`，非法一律空。
- `formatActivitySummary(items)`：仅 active 分桶计数→`子代理 N · 后台任务 M`（只显示非零桶；全空空串）。
- `formatActivityLine(item,nowMs)`：`状态 · 耗时` 起，按可得字段依次附 phase/轮次/合法步数/tokens/最近活动；未知省略；绝不输出百分比/ETA/编造步数或总数。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| 新 ActivityText 测试 | `.\bin\Debug\qa_CLFActivityText.exe` | **PASS — 8 tests / 76 asserts**，exit 0 |
| 全量回归首跑 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **80/81**；唯一失败 `qa_CLFCuaWin32Windows`（既有真实窗口枚举 HT-02）——见下观察项 |
| 单测复跑 | `ctest ... -R '^qa_CLFCuaWin32Windows$' --output-on-failure` | PASS 1/1，1.35s，exit 0 |
| 全量回归复跑 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **81/81 passed，11.77s**，exit 0（原80+新1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

**观察项（非本批代码路径）**：全量首跑 `qa_CLFCuaWin32Windows` 失败于 `src/test/qa_CLFCuaWin32Windows.cpp:187`（HT-02 真实枚举：隐藏/零客户区过滤、超长标题截断、app/client尺寸元数据、无 shell 类泄漏），8 tests/99 asserts 中 1 条失败；单测复跑与全量复跑均通过。该测试依赖桌面可见窗口枚举，可能受测试时桌面窗口瞬时状态影响；本批未修改任何 CUA/Win32 代码，记为观察项不掩盖。此前历史 `qa_CLFAsyncTaskManager` AB-10 偶发仍为另一观察项。

新增 `qa_CLFActivityText` 覆盖（8 tests）：
1. 状态词表三项精确。
2. phase 五项：Unknown/空省略；Starting/WaitingModel/Finalizing/ExecutingTool（含 step 空、含 ESC/双向 U+202E/中文的 step 净化后 ASCII ≤40 无原文）。
3. 短标签：正常 ASCII 保留、空白折叠 trim、中文→`??`、U+202E→`?`、ESC→`?`；41 个 a→40 字符=37a+`...`；4000 个中文→≤40 ASCII 以 `...` 结尾且不含中文；maxChars=3/0/未超长边界。
4. iteration -1/0 空，1/12 正确；steps total≤0/completed<0/completed>total 省略，0/3、3/3 正确。
5. tokens -1 空，0/999 整数，1000=1.0k，1200=1.2k，1299=1.2k（截断），9999=9.9k，10000=10.0k。
6. elapsed now=start→0s、2500-1000→1s、start未来→0s、未知→空；age 正常 2s、随 now 到4s、last=start/now 有效、未来/早于 start/负值无效。
7. 摘要空→空、两子代理+一后台→`子代理 2 · 后台任务 1`、仅各自桶/减少后准确。
8. 展示行含全字段精确串 `运行中 · 5s · 执行工具 read_file · 第 2 轮 · 1/3 步 · ≈1.2k tok · 最近活动 1s 前`；无 `%`/ETA/百分比；无 progress start 未来→`运行中 · 0s`；非法字段省略→`运行中 · 5s`；Finishing start 未知→`收尾中`。

## 三、未做 / 偏差（不宣称）

- **纯函数未接入任何 UI**：ActivityBar 隐藏/显示、F2 面板、`/tasks`、activity_bar=false、plain 抑制、排序 Running 优先+startedAt 升序、最多8行/溢出 `… 另有 N 项（/tasks）`、与 Ctrl+O/F12/确认互不干扰均未做（ACT-08）。
- 仍无真实 ActivitySource/进度采集：Subagent/BackgroundShell managers 未接 Hub；观察项的真实计时/线程安全不由此纯函数证明；无 ACT-09..11 类型化通知 tap。
- 冻结词表个别空格/措辞为本实现选择（如 `第 N 轮`、`N/M 步`、`最近活动 Ns 前`、ASCII `...` 省略）；若正式 oracle 指定不同排印可能需统一调整；未正式执行 UI-PRG 整条。
- displayed data 的 `m_name` 尚未在 Hub/source 侧统一强制净化（source 应调用 normalize）；formatActivityLine 目前不输出 m_name，F2 行待接。
- 之前缺口仍在：ActivityBar/F2//tasks/Progress、plain renderer、DiffCard、详情分区/复制/滚动锚定、其他工具 stats、typed warnings/safeInput。无正式 UI-M/阶段 PASS；90 项未整体回填。

## 四、下一步

将 Subagent/BackgroundShell 真实只读 source 接入 Hub（原子快照/epoch/终态移除）；TUI 活动条/F2//tasks 使用 `CLFActivityText` 冻结词表与排序；或继续 V1 的 DiffCard/plain/详情。
