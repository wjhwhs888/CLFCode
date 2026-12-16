# UI 界面信息显示优化 — verbose execute_command 短 stdout 去重修复

- **日期**：2026-12-16（Round41）
- **基线**：v0.13.1；`28a3543`（详情分区第二阶段）
- **触发**：前批真实 verbose smoke18 中 `execute_command echo hello` 的短 stdout 一次 compact 内联 `hello`，详情分区又 `stdout (1 行): hello`（同一行两次）。
- **状态**：**已修成功且 1–2 个非空 stdout 行的重复；真实 verbose 复测 echo hello 只显示一次。** 仅限该情形，不是完整详情/阶段验收。

## 一、修复
`CLFView/CLFUiProjector.cpp`：
- `detailFromFacts` 局部标记：某工具详情已由结构化事实决定（包括“无需额外文本”），末尾不再因 copyText 为空回退 raw summary。
- execute_command 成功且 `m_stdoutLineCount>=1 && <=2`：判定 stdout 已由既有 compact 非空行内联 →
  - stderr 为空：copyText 留空（detailFromFacts=true，阻止 raw JSON fallback）；detailed/verbose 只显示标题+既有内联 stdout，不重复、不加空 stderr 分区。
  - stderr 非空：detail 只生成 `stderr (N 行):` 分区（stdout 不重复；stderr 仍净化/空判定）。
- 其它（成功 stdout 0 行/ >2 行、失败、未知行数）：原两分区 stdout/stderr 详情不变；read_file content 分区不变；diff/generic fallback 不变。Renderer/Store/Adapter 无改动。

## 二、验证
- `cmake --build build --config Debug -j6` exit0。
- `qa_CLFUiProjector` **14 tests / 439 asserts PASS**（原433；更新短期望并新增短stdout空stderr用例）：
  - 成功 stdout2行 hi/line2 + stderr1行 warn：block.lines 为 hi,line2（compact内联），copyText 仅 `stderr (1 行):\nwarn\\x1B[31m`（不再重复 stdout）；ESC净化无raw。
  - 成功 stdout1行 hello、stderr空、summary含RAWJSON：copyText 空（不回退raw），lines仅 hello，标题 `✓ execute_command echo hello · 退出 0 · 1 行`。
  - 双空输出仍两空分区；成功长/失败仍两分区；read_file content 分区断言仍过；adapter 8/85 回归 pass。
- 全量 `ctest --test-dir build -C Debug --output-on-failure -j6`：**84/84 passed，15.25s** exit0；`--version` v0.13.1。
- 真实 verbose CUA smoke19（temp config verbose=true）：execute_command echo hello 屏幕 `[OK] execute_command echo hello · 退出 0 · 1 行` / `  hello` / `done`；无 stdout 标签重复/无raw JSON；`/exit` 正常；temp已删。截图 `testCLFCode/ui_test/results/rich-details-dedup-smoke-20261216/verbose-short-stdout-dedup.png` + README。

## 三、边界
- 仅成功短 stdout 已内联情形；**失败 execute_command** compact 诊断（stderr优先/最多3行）与详情 stdout/stderr 全分区仍可能重复部分行，未修；长 stdout>2 只有摘要行无内联重复；stderr非空短 stdout真机未测（自动已断copy只stderr）。
- 去重后短成功且stderr空时 verbose 不再显示 stdout/stderr 空标签，依赖 compact 行；不是设计完整详情。其他工具详情/专用复制/锚定/DiffCard、V2 progress observer/tap 仍未做。
- 无正式 UI-M/golden/阶段 PASS；90项未整体回填。

## 四、下一步
V1：web_fetch/write详情结构化、失败诊断去重、复制/锚定/DiffCard；V2：progress observer/typed notification tap/多active边界。
