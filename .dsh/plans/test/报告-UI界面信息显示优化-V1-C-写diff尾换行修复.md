# UI 界面信息显示优化 — V1-C 写 diff 尾换行幽灵计数根因修复与复测

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `143a8cb`（上批真实写冒烟发现 2 行 `alpha\nbeta\n` 报 `+3 -0`，未修）
- **依据**：上批观察缺陷；设计 v1.2 §13.1/§13.7 的事实准确性要求
- **状态**：**根因已修（`CLFDiff.cpp splitLines`），自动回归 + 真实 CUA 复测（11 字节含尾换行文件报 +2 -0，detailed 仅两行）。** 完整 DiffCard 仍未做，非阶段验收。

## 一、根因与修复（修根）

- 文件：`src/CLFCapabilities/FileOps/CLFDiff.cpp` 内部 `splitLines(text)`。
- 旧逻辑：每个 `\n` 已在循环内 push 当前行并清空 `current`；循环后条件却是 `if (!current.empty() || !text.empty() && text.back() == '\n') lines.push_back(current);`。末尾是 `\n` 时 `current` 已是空串，却被再次 push → **幽灵额外空行**。
  - `"alpha\nbeta\n"` → 旧 `[alpha, beta, ""]` 3 行（空文件新建 diff 将第3空行计为 Add → +3）；
  - `"\n"` → 旧 `["",""]` 2 行；`"a\n\n"` → 旧 `[a,"",""]` 3 行。
- 修复：尾循环后仅 `if (!current.empty()) push`。末尾 `\n` 已结束上一行，不再制造幽灵行；空文件仍 0 行；单独 `\n` → 1 个空行；文件中间空行仍为真实行。
- 行为边界：只补末尾换行（`"a\nb"`→`"a\nb\n"`）现在行数相同、diff 0/0（不再显示 +1 空行）。这是行语义的预期结果；文件字节确有变化仍由写入工具成功结果表达；如未来要显示 `\ No newline at end of file` 可另加标记，不在本次。
- 该 preview diff 统计同时被旧 legacy `displayResult` 与新 rich 标题使用，故两者计数一起修正；未改旧 preview 行格式。

## 二、自动验证

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0（首次 test 传参 const string→const char* 编译错，修正 `.c_str()` 后成功） |
| Diff 能力测试（扩写） | `.\bin\Debug\qa_CLFCapabilities.exe` | **PASS — 14 tests / 78 asserts**，exit 0（新增 S5b） |
| 已有插件文件 diff | `.\bin\Debug\qa_CLFPluginFileOps.exe` | PASS — 17 tests / 102 asserts，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **82/82 passed，24.88s**，exit 0 |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增 `S5b 行切分根因回归：末尾换行终止上一行，不造幽灵空行（新建2行文件 +2 非+3）`：
- `""→"alpha\nbeta\n"`：added=2 removed=0 hunks=1；Add 行文本仅 `alpha`,`beta`。
- `"alpha\nbeta\n"→""`：removed=2 added=0。
- `""→"\n"`：added=1 且唯一 Add 为空串；反向 removed=1。
- `""→"a\n\nb\n"`：added=3 文本 `a`, 空行, `b`；`""→"a\n\n"`：added=2。
- `""→"a\nb"`：added=2；`"a\nb"→"a\nb\n"`：0/0 且 lines 空；空→空空。
- 既有 S5 `"a\nb\n"→"a\nc\n"` 仍 +1 -1；既有 F5 插件 diff 仍过。

## 三、真实 CUA 复测（开发者，非正式 UI-M）

- Windows Terminal 新窗口 `CLFCode UI smoke6 eolfix`；pwsh 启动 `bin\Debug\CLFCode.exe`；NO_COLOR 非空 → rich color=off ASCII；local `deepseek-flash`。
- 第1轮请求创建 `testCLFCode/ui_test/tmp/rich-diff-eol-smoke/new.txt` 两行 alpha、beta：实际字节 10 `alpha\nbeta`（无尾换行）；rich compact `[OK] write_file …new.txt · +2 -0 · 1 hunk`；Ctrl+O detailed 仅 `1 + alpha / 2 + beta`。
- 第2轮明确要求 `newline.txt` 严格 **11 字节** `alpha\nbeta\n`（两行且第二行末尾保留换行）：PowerShell 读取实际字节数 **11**、内容 `alpha<LF>beta<LF>`；rich compact 显示 `[OK] write_file …newline.txt · +2 -0 · 1 hunk`；Ctrl+O detailed 仅两行 `1 + alpha`、`2 + beta`，**无 `3 +` 幽灵空行**。修复前同内容（上批 `143a8cb` 的 new.txt）真实报 `+3 -0`。
- `/exit` 正常退出、窗口关闭、scratch 已删。截图/说明：`testCLFCode/ui_test/results/rich-write-diff-eol-fix-20261216/`（`write-diff-fixed-compact.png`、`write-diff-fixed-ctrl-o-detailed.png`、README.md）。

## 四、边界 / 不宣称

- 只修尾部换行幽灵行；完整 DiffCard 仍未实现：无 24/12/6/60 阈值展示、逐 hunk 折叠/展开、added 绿/removed 红、专用复制去装饰；detailed 仍是旧预览格式文本整体 Muted；旧 `@@ -1 +1 @@` 新文件格式未改。
- 只真实冒烟“新建两行含/不含尾换行”的 write_file，未真实覆盖 edit_file/删除/重命名/二进制/CRLF/大 diff 截断/legacy 模式界面；自动 S5b 覆盖 trailing newline、中间空行、无尾换行、只补尾换行。
- 其它缺口仍在：Activity 真源/UI、plain、详情分区/复制/滚动锚定、其余工具 stats、typed warnings/safeInput。无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 五、下一步

完整 DiffCard（阈值/折叠/着色/复制）；真实 ActivitySource + 活动条/F2//tasks；或 plain/详情分区。
