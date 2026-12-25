# UI 界面信息显示优化 — 写操作 create/update 事实与新建/空文件摘要

- **日期**：2026-12-25；基线 `6dce832`（v0.13.1）；本轮代码 `d84d35b`。
- **依据**：已批准《设计-UI界面信息显示优化》v1.2 §13.1（outcome/元数据事实，owner 在 ToolExecutor）与 §13.2（create 有 N 个 added 显示 `✓ 新建 path +N −0`；N=0 显示 `✓ 新建 path · 空文件`）。属 DiffCard 语义第一阶段，**不是完整 DiffCard**。
- 目标：补齐此前 `CLFToolOutcomeMeta::m_operation/m_path` 只有字段定义、后端从未填充的缺口；新建/空文件在默认 rich 有语义结果行，update 仍保持既有 `write_file` 标题与原行号红绿 diff。

## 实现

- `CLFCore/CLFToolExecutor.cpp`：`WritePreview` 增 `existed`；`prepareWritePreview` 保存 `fileService->readFile(...)` 的布尔返回（成功读到=已存在；读失败仍按旧语义为空快照，用于新建预览，**不改变**预览结果）。准备成功后 `PreparedCall.previewOperation = existed ? "update" : "create"`；`edit_file` 只能预览已存在内容，同样自然为 update。不引入 guessing：`m_operation` 只由预览读文件结果决定。
- `PreparedCall` 增 `previewOperation`；finalize 仅成功写工具且 operation 非空时填 `outcomeMeta.m_operation/m_path`，并把已有 `previewAdded/previewRemoved/previewHunks/previewDiffTruncated` 也赋给无文本 diff 的合法写（新建空文件/写回同内容 stats 为真实 0/0/0；不再保持 -1 未知）。有文本 diff 时才复制旧 m_diffLines/m_diffFullLines。
- `CLFUiProjector::onToolFinished`：仅 `meta.m_operation=="create" && outcome==Success` 时，把初始结果行改为 `makeToolTitle(prefix, "新建", targetSafe)`；动作行仍 `⚙ write_file path`；update/失败/无 operation 的旧事件保持原工具名标题。diff 统计块在 create 且 `added+removed==0` 时追加 `· 空文件`。新建有改动时原 diff 阈值/折叠/绿红tone照常复用（`✓ 新建 path · +N -0 · 1 hunk`）。
- 无 model-visible 变更、无写盘语义/确认/TOCTOU 改变、无 ABI/发布枚举改动。

## 自动验证

| 项 | 结果 |
|---|---|
| `cmake --build build --config Debug -j6` | exit 0 |
| `qa_CLFToolExecutor` | **21 tests / 335 asserts PASS**（21/320 → +15）：真实 write_file 新建→`m_operation=create`、`m_path`；已有文件→update 且 counts 由预览得出；新建空→create、0/0/0、无 diff lines；仍断言 full>32 样式对齐 |
| `qa_CLFUiProjector` | **19 tests / 538 asserts PASS**（18/521 → +1/+17）：create→`✓ 新建 new.txt · +1 -0 · 1 hunk` 且小新建 diff 可见；空→`✓ 新建 new.txt · 空文件`；update/旧无 operation→`✓ write_file …`；失败 create 不显示「新建」 |
| `qa_CLFViewRenderer` | 22 tests / 498 asserts PASS（未改） |
| `qa_CLFViewStore` | 13 tests / 251 asserts PASS（未改） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **85/85 passed，12.33s**，exit 0；`CLFCode.exe --version` = v0.13.1 |

## 真实 color-on smoke53（开发者 CUA，非正式）

- 证据目录 `testCLFCode/ui_test/results/rich-write-create-empty-smoke-20261225/`：README + 2 PNG。
- 新自建 Windows Terminal 窗口、仅该进程移除 NO_COLOR、local deepseek-flash 默认配置。真实 prompt 要求模型只用 write_file 新建 `ui-create-smoke.txt`（两行 `NEW-CREATE-A`/`NEW-CREATE-B`）和 `ui-empty-smoke.txt`（content 空字符串）。实际显示：
  - `✓ 新建 ui-create-smoke.txt · +2 -0 · 1 hunk`，下为原行号 `1 + NEW-CREATE-A`、`2 + NEW-CREATE-B`（绿色）；
  - `✓ 新建 ui-empty-smoke.txt · 空文件`（无 +0 -0），动作行均为 `⚙ write_file …`。
- 随后真实要求再次 `write_file` 更新已存在 `ui-create-smoke.txt` 为 `NEW-CREATE-A`/`NEW-CREATE-C`：显示 `✓ write_file ui-create-smoke.txt · +1 -1 · 1 hunk`、`1   NEW-CREATE-A` 灰、`2 + NEW-CREATE-C` 绿、`2 - NEW-CREATE-B` 红，无「新建」误称。磁盘读回 26 字节/两行正确，`ui-empty-smoke.txt` 0 字节。
- `/exit` 正常返回 PowerShell；关闭自建窗口；进程数 0；两份 scratch 已删；未触碰用户两张未跟踪截图/原隐藏窗口。

## 边界 / 未完成

- 真机仅 color-on 单 hunk 新建 2行、空文件、1行更新；更新为同内容/覆盖为空/失败/取消/多 hunk 只由自动或未真机。
- 当前文件插件只有 read_file/write_file/edit_file/list_directory，没有删除工具，**delete 未实现**；binary 操作/不展示内容未做。只实现了设计 §13.2 的 create/空文件摘要部分。
- 全局 60/多文件预算（UI-DIF-03）、完整 DiffCard、plain 新 renderer、详情分区/复制/锚定等仍缺；整体目标未完成 active，不标阶段 PASS。
