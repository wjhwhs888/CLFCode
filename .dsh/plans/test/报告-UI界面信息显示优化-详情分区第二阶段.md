# UI 界面信息显示优化 — V1-C 详情可读分区第二阶段（read_file 正文 + execute_command stdout/stderr）

- **日期**：2026-12-16（用户要求续做 V1/V2 关键项后的首批）
- **基线**：v0.13.1；`1df4a74`
- **依据**：设计 v1.2 §3.3/§13.7 详情安全可读展示；上阶段缺口“Ctrl+O/verbose 仍是 raw summary JSON”
- **状态**：**read_file 成功详情改为从结构化域事实的 `content (N 行):` + 净化正文；execute_command 详情改为 `stdout (N 行):` / `stderr (N 行):` 分区（空状态 `(空)`）。自动测试 + 真实 verbose 冒烟确认。仍为文本分区第一阶段，不是完整详情黄金设计。**

## 一、实现

- `CLFTypes/CLFToolFacts.hpp` `CLFToolOutcomeMeta` read 专属追加：
  - `bool m_readContentKnown=false; std::string m_readContent;`
- `CLFCore/CLFToolExecutor.cpp` `enrichReadFileFacts`：成功文本解析 `content` 后设 `m_readContentKnown=true; m_readContent=content;`（空文件也 known；图片/失败保持 false/空）。模型可见 handler result JSON 不变，不改 read_file 语义。`enrichReadFileFacts` 已有解析，无需新 I/O。
- `CLFView/CLFUiProjector.cpp` `onToolFinished` 在标题后、diff 分支前生成详情 copyText（仍由 Renderer detailed/verbose 以两格缩进 Muted 显示，Store 256KiB/块、8MiB/store 预算继续生效）：
  - `execute_command` 且 stdout/stderr 两行数都>=0：`stdout (N 行):\n<sanitized stdout>\nstderr (M 行):...`；空输出写 ` (空)`；stdout 若末字符非换行补换行；stderr 尾换行裁掉；控制字符经 `sanitizeUntrusted`（ESC→字面转义等）。
  - `read_file` Success 且 `m_readContentKnown`：`content (N 行):` + `\n` + 净化正文；空内容 `content (0 行): (空)`；裁尾换行。非成功或旧事件无 known → 保留原 summary 净化 fallback。
  - 其它工具（web_fetch/probe/generic）保持原 copyText（`ev.m_summary`）；成功写 diff 有预览仍优先使用安全 diff 预览文本（原逻辑）。
- 未改 Projector 标题/compact lines、Renderer/Adapter、Store、legacy；未改模型可见输出。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| Projector（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 14 tests / 433 asserts**（原 13/421；新增详情分区测试） |
| ToolExecutor（扩写） | `.\bin\Debug\qa_CLFToolExecutor.exe` | **PASS — 15 tests / 202 asserts**（原15/194；readContentKnown/content 断言） |
| Adapter/Renderer 回归 | `qa_CLFViewTerminalAdapter` 8 tests/85；`qa_CLFViewRenderer` 7 tests/101 | PASS，exit0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，32.67s**，exit0（耗时偏高但全过） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit0 |

新增测试：
- `qa_CLFToolExecutor`：合成 read_file 成功 `content="data"`、真实临时文件完整/部分/越界（空内容）均检查 `m_readContentKnown=true` 且 `m_readContent` 等于已返回正文（空串/null 对应）；模型可见 JSON 原样测试仍过。
- `qa_CLFUiProjector` 新 `V1-C 详情分区第二阶段`：
  - read_file meta `m_readContent="第一行\nsecond\n\x1B[31mred\n"`：copyText 含 `content (3 行):`、正文中文/换行、ESC 仍被净化为 `\x1B[31m` 字面、无 raw JSON `success`。
  - execute_command stdout `"hi\nline2\n"` stderr `"warn\x1B[31m\n"`：copyText 精确 `stdout (2 行):\nhi\nline2\nstderr (1 行):\nwarn\x1B[31m`（字面转义），无 ESC/raw JSON。
  - 双空输出：精确 `stdout (0 行): (空)\nstderr (0 行): (空)`。

## 三、真实 TUI verbose 冒烟（开发者非正式）

- `ui.verbose=true` 临时 config，smoke18，NO_COLOR rich color off，local deepseek-flash：
  - read_file VERSION → `[OK] read_file VERSION:1-1 · 1 行 · 9 B` 下缩进 `content (1 行):` / `v0.13.1`，再紧凑最终答复 `v0.13.1`。**不再显示 raw JSON**。截图 `read-file-content-section.png`。
  - execute_command `echo hello` → 标题 `[OK] execute_command echo hello · 退出 0 · 1 行`；下方 compact 内联 `hello`；verbose 详情 `stdout (1 行):` / `hello` / `stderr (0 行): (空)`；回答 done。截图 `execute-command-stdout-stderr-sections.png`。
  - `/exit` 正常退出；temp 配置已删。
- 证据 `testCLFCode/ui_test/results/rich-details-readable-smoke-20261216/`（README+2png）。

## 四、未做 / 已知问题（不宣称完整）
- **短 stdout 重复**：成功 execute_command ≤2行 stdout 已由 compact inline 显示，detailed/verbose 再次在 `stdout (N 行):` 重复同一行（真机已见）。属显示噪音，后续可去重/选择替换；不把 UX 当通过。
- 详情仅覆盖 read_file 成功文本 + execute_command stdout/stderr。web_fetch 依旧 raw summary（虽有状态标题），write diff旧预览文本、其他工具 raw summary；无完整输入 part（m_safeInput 仍空）、无文件 excerpt 专用渲染、无完整 DiffCard 阈值/hunk 折叠/增删着色/专用复制去装饰/滚动锚定；无 Copy 按钮/按键复制 copyText。
- read partial/truncated 的 copyText 未映射后端 truncated 标记（仅 Store 256KiB/8MiB 会截断标）；大内容会重复 copy（meta + summary）内存成本未压测；真实失败 stderr 非空/大输出/控制字符/UTF8/8MiB淘汰未真机。
- 无 progress observer/typed tap等 V2 缺口改变；无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 五、下一步
V1：web_fetch/write 详情结构化、去重短 stdout、复制/锚定/DiffCard；V2：progress observer/typed notification tap 或 activity 边界。继续按最终交接优先级。
