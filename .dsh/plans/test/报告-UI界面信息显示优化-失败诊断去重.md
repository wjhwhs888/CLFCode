# UI 界面信息显示优化 — Ctrl+O/verbose 失败工具诊断行去重（Renderer）

- **日期**：2026-12-16（Round43）
- **基线**：v0.13.1；`41ecc21`（web_fetch 详情）
- **触发**：前批备注失败 execute_command compact 诊断行与 stdout/stderr 详情分区可能重复。
- **状态**：**Renderer detailed/verbose 对 ToolInvocation 的块摘要行与详情 copyText 完全相同文本去重；不同告警行保留；compact 路径不变。自动测试 + 真实失败命令 verbose 冒烟。** 非阶段验收。

## 一、修复
`src/CLFTUI/CLFViewRenderer.cpp` 默认块分支：
- 仅 `(m_detailed||m_verbose) && !block.m_copyText.empty() && block.m_kind==ToolInvocation` 时先 `splitRawLines(copyText)` 作详情行集合；
- 输出 block.m_lines 时，若某 line.m_text 与任一详情行**完全相等**则跳过；否则照常 appendStyled（保留原 tone，如 typed warning Warning）。
- 随后照原样输出 copyText 的 Muted 行（净化/预算/截断标识均不变）；compact 分支 detailLinesForDedup 为空，输出不变。
- 对 execute_command 失败：block.lines 原 compact 诊断（stderr优先/最多3行）与 copyText stdout/stderr 分区相同行仅一份；stdout/stderr 分区完整保留包括第4+行；差异告警仍保留。
- 对短成功：前批已在 Projector 去除重复 stdout，本层同样安全（无相同行）；read_file/Web/diff copy不变；其它块类型不受影响。

## 二、自动验证
环境 VS18 Debug v0.13.1。

| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| Renderer（扩写）`qa_CLFViewRenderer.exe` | **8 tests / 130 asserts PASS**（原7/101；新增失败诊断去重+段间空行回归） |
| Projector/Adapter 回归 | `qa_CLFUiProjector` 15/451、`qa_CLFViewTerminalAdapter` 8/85 PASS |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，22.35s** exit0（含分隔空行修正后终跑；更早一次12.26s同通过） |
| `--version` | v0.13.1 exit0 |

新增测试 `detailed/verbose 去重：失败 execute_command…`（经真实 Projector→Store→Renderer）：
- meta Failure/ProcessExit/exit2, stdout=`out-line\n` count1, stderr=`bad\x1B[31m\nsecond\nthird\nfourth\n` count4, typed warning `WARN keep`；summary raw JSON。
- 投影后 block.lines=4（1 warning + 3 stderr诊断行；失败 compact 优先 stderr）；copyText 精确 `stdout (1 行):\nout-line\nstderr (4 行):\nbad\x1B[31m\nsecond\nthird\nfourth`（控制符净化、无raw、stdout/stderr 间无多余空行）。
- compact：`  WARN keep`/`  bad\x1B[31m` 各1；不含 `fourth`（只前3诊断）与 `stdout (1 行):`；与修复前一致。
- detailed 与 verbose 各：`WARN keep` 1次且 tone Warning 仍保持；`bad\x1B[31m`/`second`/`third` 各1次（原先会各2次）；`fourth` 1次（只详情完整）；`stdout (1 行):`/`out-line` 各1次且 `out-line\n  stderr (4 行):` 相邻无空行；无 RAWJSON。
- 附：`appendSection` 生成 stdout/stderr 段前裁掉上段 raw 自带尾换行再补一个分隔换行，修复真实 smoke21 中 stdout/stderr 间多出一空行的观感。

## 三、真实 verbose CUA（smoke21 开发者）
- 临时 ui.verbose=true config，NO_COLOR rich color off，local deepseek-flash，CUA 请求真实 `execute_command powershell -NoProfile -Command "Write-Output out-line; [Console]::Error.WriteLine('err-line'); exit 2"`：
  - smoke21 首次：`[FAIL] … · 退出 2` 下 `stdout (1 行):` / `out-line` /（一空行）/ `stderr (1 行):` / `err-line` / `done`；已证明 stderr 不重复，但发现段间多一空行。
  - 修 `appendSection` 后 **smoke22 复测**（最终证据截图已替换）：屏幕 `[FAIL] execute_command powershell … · 退出 2` / `  stdout (1 行):` / `  out-line` / `  stderr (1 行):` / `  err-line` / `done`，**无空行**；stderr `err-line` 只一次，stdout `out-line` 只在详情，无 raw JSON；`/exit` 正常、temp 已删。
  - 证据 `testCLFCode/ui_test/results/rich-fail-detail-dedup-smoke-20261216/failed-command-no-duplicate-diagnostics.png`（smoke22）+ README。
- 真实仅 exit2、stdout/stderr各1行；多行/告警混合/长输出只自动；不丢内容。

## 四、边界/未做
- 只精确相同文本匹配；相似但不完全相同的重复摘要不会被删；不同 warning 保留很好，但若 warning 与 stdout 同文本会合并一份（自动用例不含该极端）。
- 未改失败诊断的原始内容/行数优先级，未改模型可见；其它工具详情结构化（write diff最终/DiffCard）、专用复制/锚定、V2 progress observer/typed notice tap/多active压力仍缺；无阶段 PASS/90项回填。
- 下一步：DiffCard/写diff详情、复制/锚定；V2 progress observer/typed notice tap。
