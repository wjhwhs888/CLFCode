# UI 界面信息显示优化 — V1-B CLFViewText 净化与宽度验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始提交 `24dcfd4`（V0 基础/V1-A ViewStore 已入库；本批仅纯文本工具，未接 renderer）
- **依据**：设计 v1.2 §八/§13.7；测试 v1.0 UI-DET-09（净化精确字节）、UI-DET-08（宽度截断/硬换行的纯函数部分）
- **状态**：**V1-B `CLFViewText` 纯函数已实现并通过新增自动化；非 V1/正式测试整体验收，界面输出未变。** 未执行项不写成 PASS。

## 一、实现

- 新增 `src/CLFView/CLFViewText.hpp/.cpp`（`clf_view`，只依赖 `clf_types` 的 `CLFEncoding`/`CLFTextUtil`）：
  - `sanitizeUntrusted(raw)`：先把非法 UTF-8 经项目 `CLFEncoding::sanitizeUtf8` 逐非法字节替换为 U+FFFD；再按合法码点输出可见安全文本：
    - CRLF / 孤立 CR → 单个 LF；LF 保留并重置显示列；
    - TAB → 从当前显示列补空格至下一 4 列停靠位（列按输出文本显示宽度计，含 CJK 宽 2、已转义 `\xHH` 宽 4）；
    - 除 LF/TAB/CR 外 C0、DEL、C1（U+0080–U+009F）→ 两位大写 `\xHH`（NUL→`\x00`、ESC→`\x1B`、U+0085→`\x85`；**C1 按码点低字节显示，不输出其 UTF-8 编码的多个字节**）；
    - U+202A–202E、U+2066–2069 双向控制符 → 四位大写 `\uXXXX`（如 U+202E→`\u202E`）；
    - 其余合法 UTF-8（CJK/emoji/组合符/ZWJ 等）原样保留；ESC/CSI/OSC/BEL/BS 等注入只变可见反斜杠文本，输出不含原始控制字节。
  - `displayWidth(s)`：项目渲染口径 `CLFTextUtil::renderDisplayWidth`（与 FTXUI 布局同表；ASCII=1、CJK/宽 emoji=2、其余宽表外=1）。
  - `truncateToWidth(s, maxWidth, ellipsis="…")`：单行紧凑截断总宽≤maxWidth（含省略号宽度）；不切 UTF-8 码点；已适配原样；maxWidth≤0 返回空；宽 emoji 不半切；省略号宽>maxWidth 时退纯前缀截断。
  - `wrapToWidth(s, maxWidth)`：按显示宽度单遍切段、不丢内容、不劈 UTF-8 码点；maxWidth≤0 返回原串单段；空串返回空向量。输入约定为已净化单行文本（换行由调用方先按 LF 拆）。若单字符本身宽于 maxWidth（小于基准宽 20 的极端）则该整码点单独成段（保内容优先，不进入死循环）。
- `src/CMakeLists.txt`：`clf_view` 增源 `CLFView/CLFViewText.cpp`；`src/test/CMakeLists.txt`：新增 `qa_CLFViewText`（链接 `clf_view`）。

## 二、实际执行（自动）

环境：Windows，Visual Studio 18 2026 多配置 Debug，基线 v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0；`CLFViewText.cpp`、`qa_CLFViewText`、`CLFCode.exe` 生成 |
| 新文本测试 | `.\bin\Debug\qa_CLFViewText.exe` | **PASS — 10 tests / 132 asserts**，exit 0 |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **76/76 passed，11.82s**，exit 0（原 75 + 新 1） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

`qa_CLFViewText` 覆盖：
- CRLF/孤立 CR→LF；LF 保留。
- 逐字节验证 C0 全部值（除 LF/TAB/CR）和 DEL → 两位大写 `\xHH`；输出无原始控制字节。
- ESC/CSI/OSC/BEL/BS 注入被转义（`\x1B[31m...`、`\x1B]0;...\x07`）。
- UTF-8 C1 U+0080/0085/009B/009F → `\x80`/`\x85`/`\x9B`/`\x9F`。
- 双向控制 U+202A、U+202E、U+2066、U+2069 → `\uXXXX` 大写。
- TAB 列停靠：列 0/1/2/3/4、CJK 宽 2、换行重置、已转义控制文本宽 4 后补齐空格。
- 非法 UTF-8：孤立 0xFF/续字节 0x80、过长编码 C0 AF、孤立代理 ED A0 80 → U+FFFD（按项目 `sanitizeUtf8` 逐非法字节口径）。
- 合法 CJK/emoji/e + 组合符 U+0301/ZWJ 原样；综合样本净化幂等且无控制字节。
- 宽度：ASCII/CJK/emoji/空串；截断含省略号计宽、宽 emoji 不半切、自定义省略号、边界 0/恰好适配；硬换行 ASCII/CJK/emoji 分段、拼接等于原文、每段≤maxWidth。

## 三、未做 / 未宣称

- 本批仅是 `clf_view` 纯文本工具；**未接入 renderer/projector/Store 渲染路径，实际界面无变化**。
- UI-DET-09 的正式 oracle 还包含所有块类型在实际 rich/plain 输出的宽度不变量、plain/rich 共用净化等；当前只证明了纯函数层，**不把整条 UI-DET-09/08 记为正式 PASS**。
- 未做：projector 域事件映射、后端工具 facts（outcome/invocation/duration/diff）、rich/plain renderer、DiffCard、详情视图/上限、`Ctrl+O`/verbose、Activity/PRG、SUB/JOB/E2E、人工 M 项；90 项正式执行表未回填。
- 未实现 `sanitizeShortAsciiLabel`（PRG 短标签）等后续需要的能力；`CLFViewText` 未被 `CLFViewStore`/`CLFRepl` 调用。

## 四、下一步

V1-B 继续：`CLFUiProjector` 消费领域事件 → `CLFViewEvent`（身份/终态/assistant 流式/Diff/通知/瞬态），并接入后端工具事实字段；之后 V1-C renderer/Store 接线与正式 oracle 回填。
