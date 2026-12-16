# UI 界面信息显示优化 — V1-C web_fetch 可读详情分区（HTTP + 实际接收 body）

- **日期**：2026-12-16（Round42）
- **基线**：v0.13.1；`7596eec`（短 stdout 去重）
- **依据**：续做 V1 详情可读性；上阶段遗留“web_fetch 依旧 raw summary”
- **状态**：**web_fetch 成功响应在有结构化 body 事实时，verbose/detailed 显示 `http <status>` + `body (<实际字节>):` + 净化后的实际已接收文本；二进制省略、截断标注、空表示空；不输出 headers/raw JSON。** 自动测试 + 真实 verbose 冒烟。仍非完整 HTTP/分区黄金详情。

## 一、实现
- `CLFToolOutcomeMeta` web 专属追加 `bool m_webResponseKnown=false; std::string m_webBody;`
- `enrichWebFetchFacts`：成功 JSON 的 `body` 字符串 → `m_webBody=body; m_webResponseKnown=true; m_webBodyBytes=m_webBody.size()`（空 body known 也 true）。失败保持 false/空（不造）。headers 仍不在新详情。
- `CLFUiProjector::onToolFinished` 在 execute_command 分支之后、read_file 之前新增 `web_fetch && Success && m_webResponseKnown`：
  - `detailFromFacts=true`；detail = `http <status>\n`（status≥0）+ `body (<formatByteSize(bytes)>)[ (已截断)]:`；
  - binary → ` (二进制，省略)`（不输出 body 原文）；
  - body 空 → ` (空)`；
  - 否则 `\n` + `sanitizeUntrusted(m_webBody)`，裁掉尾部换行。
  - b.m_copyText=detail。真实 HTML 不转格式，仅原文硬换行、净化控制符；无 header 原文/raw JSON。
  - 旧事件/失败/无 body known → 原 summary fallback 保持不变；web_fetch 标题/compact 不变。
- 未改 ToolExecutor handler/模型可见 JSON；Renderer/Adapter/Store预算沿用。

## 二、自动验证
环境 Windows VS18 Debug v0.13.1。

| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| Projector（扩写）`qa_CLFUiProjector.exe` | **15 tests / 451 asserts PASS**（原14/439） |
| ToolExecutor（扩写）`qa_CLFToolExecutor.exe` | **15 tests / 208 asserts PASS**（原15/202） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，37.63s**，exit0 |
| `--version` | v0.13.1，exit0 |

- ToolExecutor web_fetch 断言新增：200 body "hello world" → known true/body 等值/size11；206 body"0123456789" truncated+binary → known/body等值/size10；失败 false/body空。结果JSON原样。
- Projector 新 `web_fetch 详情分区`：
  - status200 body含换行/ESC `html` → copyText 精确 `http 200\nbody (<N> B):\n<html>\n<body>\\x1B[31m red\n</body>\n<html>`；无ESC/无RAWJSON/无Set-Cookie（即便 summary 含）。
  - 206 binary+truncated body BINARYRAW → 精确 `http 206\nbody (9 B) (已截断): (二进制，省略)`；不含BINARYRAW；标题仍 `✓ web_fetch … · HTTP 206 · 9 B · 二进制 · 已截断`。
  - 204 empty → `http 204\nbody (0 B): (空)`。
  - 原 web_fetch 标题/缺省测试仍过。

## 三、真实 verbose TUI 冒烟（smoke20，开发者非正式）
- 临时 `ui.verbose=true` config，NO_COLOR rich color off，local deepseek-flash，CUA 请求 `web_fetch https://example.com/`：
  - 实际屏幕：`[OK] web_fetch https://example.com/ · HTTP 200 · 577 B` 下缩进 `http 200`、`body (577 B):`、真实 example.com HTML 577B 原文按宽折行；最终 `done`。**没有 raw JSON summary/headers/Set-Cookie**。截图 `testCLFCode/ui_test/results/rich-webdetail-smoke-20261216/web-fetch-http-body-detail.png` + README。`/exit` 正常、temp已删。
- 仅真机普通HTML200；binary/truncated/empty/非2xx仅自动；HTML未转纯文本/标题提取，展示原始HTML可读性有限；response headers被刻意省略（更保守但非完整详情）。

## 四、边界/未做
- web_fetch 详情不展示 headers/Content-Type/最终重定向 URL/网页标题、不做 HTML 转文本；只 body 原文+状态+大小/截断/二进制。
- 新详情 body 与 summary raw JSON 均含正文，内存/展示大 body 仍靠 Store 256KiB/8MiB预算截断但编码/UTF8安全边界未真机；真实 binary/truncated未测。
- 失败诊断 compact/详情重复仍未修；write diff 旧预览详情未最终美化；专用复制/锚定/完整DiffCard、V2 progress observer/typed notice tap/多active压力、正式90项/人工签认仍未做。无阶段 PASS。

## 五、下一步
V1：写 diff 详情/DiffCard、失败诊断去重、复制/锚定；V2：progress observer/typed notice tap；继续进行。
