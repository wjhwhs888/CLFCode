# UI 界面信息显示优化 — V1-C 写操作 diff 详情按后端样式着色（Added/Removed/Context）

- **日期**：2026-12-16（Round44）
- **基线**：v0.13.1；`f88c327`（失败诊断去重）
- **依据**：设计 v1.2 DiffCard 的 Added 绿/Removed 红/上下文灰可读性目标；本批先打通“已有写预览文本的样式→视图 tone→真实 TTY 颜色”，非完整 DiffCard。
- **状态**：**写操作成功且后端给了 previewDiffLines 时，Renderer detailed/verbose 用 tone-aware 详情行显示：Added 绿、Removed 红、摘要/context Muted；copyText 纯文本不变。Store 预算/终态冻结/幂等保护同步；自动测试 + 真机 verbose color=on 写文件实见绿新增/红删除。** 无阶段验收。

## 一、实现
- `CLFTypes/CLFToolFacts.hpp` `CLFToolOutcomeMeta` 末尾追加 `std::vector<int> m_diffLineStyles;`（与 m_diffLines 对齐：0普通/1Added/2Removed/3Context，与现有 previewDiffLines 数值一致）。
- `CLFCore/CLFToolExecutor.cpp` 成功写操作复制 `pc.previewDiffLines` 文本时同步 push `entry.second` style；不改预览生成/handler/模型结果。
- `CLFView/CLFViewTypes.hpp` `CLFViewBlock` 追加 `std::vector<CLFViewLine> m_detailLines;`（可选 tone-aware 详情行；copyText仍是纯文本回退/复制/预算对象）。
- `CLFView/CLFUiProjector.cpp` 成功且有安全 diff 文本分支：copyText 原净化拼接逻辑不变；同时填充 m_detailLines：逐行 sanitizeUntrusted；style==1→CLFViewTone::Added，==2→Removed，其余/样式未对齐→Muted。后端 m_diffTruncated 仍标 detailTruncated/原因。
- `CLFTUI/CLFViewRenderer.cpp`：detailed/verbose 内联详情时，若 block.m_detailLines 非空逐行按 dl.m_tone appendStyled（仍前缀两空格/折行/ASCII/颜色 options）；否则原 copyText 全部 Muted fallback。compact 不变，不展示详情行；tool title/行数仍原逻辑。
- `CLFTUI/CLFViewStore.cpp`：sameBlock 比较 m_detailLines 数量+内容/tone；单块超256KiB裁剪 copyText 时 clear m_detailLines；store 8MiB淘汰 clear m_detailLines，避免着色详情越过预算保留全文。预算内 tone 行保留；Closed 终态仍冻结不可被后续事件改 tone。

## 二、自动验证
环境：Windows VS18 多配置 Debug v0.13.1。

| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0（无新增错误） |
| Projector（扩写）`qa_CLFUiProjector.exe` | **15 tests / 463 asserts PASS**（原15/451） |
| Renderer（扩写）`qa_CLFViewRenderer.exe` | **9 tests / 154 asserts PASS**（原8/130） |
| Store（扩写）`qa_CLFViewStore.exe` | **12 tests / 233 asserts PASS**（原12/224） |
| Adapter 回归 | `qa_CLFViewTerminalAdapter` 8/85 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | 首跑 **83/84，1 failed qa_CLFCuaWin32Process**；隔离该 target **23 tests/293 asserts PASS**；全量复跑 **84/84 passed，12.01s** exit0 |
| `--version` | v0.13.1 exit0 |

全量首跑失败为无关的既有 CUA Win32 进程测试 `src/test/qa_CLFCuaWin32Process.cpp:507`：`expect(cursorAfter.x==cursorBefore.x && cursorAfter.y==cursorBefore.y)` false（外部光标位置变化类瞬态，测试前后实测 cursor 改变）；隔离 293 asserts 全过、全量复跑 84/84 全过、之后未复现。未改该无关测试；不是本批 diff 功能失败。如实保留记录。

### 新增/加强自动断言
- Projector `write diff 事实第一阶段` 扩写：完整预览 `m_diffLineStyles={3,1,2,3}` → m_detailLines 4行；摘要/context Muted；`+新行\x1B[31m` Added、`-旧行` Removed；文本仍净化无ESC；截断预览 `{3,1}` → Muted+Added 且 detailTruncated 保留。
- Renderer 新 `写操作 diff 详情按后端样式着色`（Projector→Store→Renderer）：compact 不含 `+added line`/RAWJSON；detailed 与 verbose均 `+added line` tone=Added、`-removed line` tone=Removed、context和摘要 tone=Muted、无raw JSON。
- Store DET-07 扩写：超单块上限/8MiB淘汰后 m_detailLines清空；预算内 toned 行保留；不同 tone 的 Closed 后续更新被终态冻结拒绝（revision不变原tone保持）。

## 三、真实 verbose+color TUI 冒烟（smoke23，开发者非正式）
- `%TEMP%` 配置副本设 `ui.color="always"`, `ui.verbose=true`；临时脚本移除 NO_COLOR 后启动；日志 `render_mode=rich color=on activity_bar=on verbose=on`；temp config/脚本加载后即删；CUA local deepseek-flash。
- 新建 scratch `testCLFCode/ui_test/tmp/ui_diff_tone_smoke.txt` = `alpha\nbeta\ngamma\n`；CUA 请求只调用一次 `write_file` 覆盖成 `alpha\nBETA\ngamma\n`，模型真实调用成功（title `✓ write_file … · +1 -1 · 1 hunk`）；读回文件为 `[alpha][BETA][gamma]`；scratch 文件+空目录随后删除。
- 实际屏幕（`verbose-color-added-green-removed-red.png`）：标题绿；diff 摘要/hunk/context 灰；**`2 + BETA` 新增行绿色；`2 − beta` 删除行红色**；后续 `done`；无 raw JSON；`/exit` 正常。证据 `testCLFCode/ui_test/results/rich-diff-tone-smoke-20261216/`（1png+README）。
- 前批详情为全 Muted 灰；现在真实 Added/Removed tone 驱动成功可见。仅小 diff（3行改1行、+1 -1、1 hunk）。

## 四、边界 / 仍不是完整 DiffCard
- 这只是**已有预览文本样式透传**；没有新 diff 域、没有扩大后端预览（仍既有32行head/tail截断等逻辑）。未实现完整 DiffCard 的 24/12/6/60 changed-line 阈值/6尾6头/Hunk展开/折叠提示交互/复制/滚动锚定；无DiffCard专用组件。
- 真机仅 write_file 修改小文件成功、+1/-1、1hunk、color on verbose on；edit_file/delete/rename/binary/CRLF/多hunk/大diff/截断真机未测。Added绿/Removed红/Context灰真机已见，其他 Warning/Error/Muted逐色范围同前。
- m_detailLines 在预算内与 copyText文案重复（内存成本）；超限裁剪清理已有自动测试但真实超大未压测。旧事件无 styles → 全部 Muted fallback（安全降级）；copyText仍为净化纯文本。
- V2 progress observer/typed notice tap/多active压力、正式90项/人工UI-M、golden 仍缺；无阶段 PASS。

## 五、下一步
V1：DiffCard 阈值/折叠/专用复制/滚动锚定；V2：progress observer、typed notice tap、多active压力。继续。
