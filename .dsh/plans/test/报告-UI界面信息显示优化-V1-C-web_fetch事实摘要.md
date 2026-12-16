# UI 界面信息显示优化 — V1-C web_fetch 工具事实与正式摘要验证报告（部分完成）

- **日期**：2026-12-16
- **基线**：v0.13.1；起始 `19fc643`（diff 尾换行根因修复）
- **依据**：设计 v1.2 §13.1 工具专属统计（web_fetch status/size/binary/truncated）；测试 v1.0 UI-FACT/VIEW 的 web_fetch 摘要部分
- **状态**：**后端 handler 结果 → ToolOutcomeMeta（HTTP 状态、实际已接收 body 字节、截断/二进制标记）→ Projector 正式标题已实现，自动测试覆盖成功/标记/失败/缺省。** 未做真实网络 TTY 冒烟；非阶段验收。

## 一、实现
- `CLFTypes/CLFToolFacts.hpp` `CLFToolOutcomeMeta` 末尾追加：
  `int m_webHttpStatus=-1; long long m_webBodyBytes=-1; bool m_webTruncated=false; bool m_webBinary=false;`
- `CLFCore/CLFToolExecutor.cpp`：
  - `extractKeyParam` 增加 `url` 分支（utf8SafeTail 上限55、保留尾52，超长 `...`）→ `invocationMeta.m_safeTarget` 为请求 URL 摘要，不再回退成 raw args JSON。
  - 新增 `enrichWebFetchFacts(meta,resultContent)`：仅 outcome==Success 时解析 handler 已返回 JSON：`status` 整数≥0→m_webHttpStatus；`body` 字符串→m_webBodyBytes=实际已接收字节（截断后的原样大小，不重构完整网络大小）；`truncated`/`binary` bool→对应标记。失败/异常/缺省保持 -1/0/false，不改模型可见 result JSON。
  - finalize handler 成功路径 `call.m_name=="web_fetch"` 时调用。
- `CLFView/CLFUiProjector::onToolFinished`：`name=="web_fetch" && Success` 时标题依次追加：
  - ` · HTTP <status>`（status≥0）
  - ` · <formatByteSize(bodyBytes)>`（1024 进制，如 1.2 KB）
  - ` · 二进制`（binary true）
  - ` · 已截断`（truncated true）
  - 缺失字段全部省略，不造状态/0 B；compact 不内联 body；copyText 仍是原净化 summary（受 Store 详情预算）。
- 说明：URL 为目标参数请求 URL 摘要，**不是重定向后的最终 URL**，不冒充 final。

## 二、实际执行（自动）

环境：Windows，VS18 多配置 Debug，v0.13.1。

| 项目 | 命令/目标 | 结果 |
|---|---|---|
| 全量构建 | `cmake --build build --config Debug -j6` | exit 0 |
| ToolExecutor（扩写） | `.\bin\Debug\qa_CLFToolExecutor.exe` | **PASS — 15 tests / 194 asserts**，exit 0（原 175 asserts） |
| Projector（扩写） | `.\bin\Debug\qa_CLFUiProjector.exe` | **PASS — 13 tests / 421 asserts**，exit 0（原 12/413） |
| 全量回归 | `ctest --test-dir build -C Debug --output-on-failure -j6` | **82/82 passed，38.39s**，exit 0（耗时偏高但全过） |
| 版本 | `.\bin\Debug\CLFCode.exe --version` | `v0.13.1`，exit 0 |

新增断言：
- `qa_CLFToolExecutor`（UI-FACTS 内 web_fetch 块）：
  - `{"success":true,"status":200,"body":"hello world"}`：outcome Success、status=200、bodyBytes=11、truncated/binary false；模型可见 result JSON 原样；`m_toolInvocation.m_safeTarget == "https://example.com/docs"`。
  - status206、body10、`truncated:true,binary:true` → 206/10/true/true。
  - `{"success":false,"error":"dns failed"}` → Failure，status=-1、bytes=-1、两标记 false（不造）。
- `qa_CLFUiProjector`：
  - status200 bytes1200 → 标题精确 `✓ web_fetch https://example.com/docs · HTTP 200 · 1.2 KB`，compact lines 空、未截断。
  - 206/512/二进制/已截断 → `✓ web_fetch https://example.com/docs · HTTP 206 · 512 B · 二进制 · 已截断`。
  - status/bytes=-1 → 仅基础 `✓ web_fetch https://example.com/docs`（省略，不造 0/200）。

## 三、未做 / 偏差（不宣称）
- **无真实 TTY/网络 web_fetch 冒烟**：没有让 local deepseek-flash 实际发起网页请求；自动测试使用 stub handler/合成结果。未验证真实库 resp 字段与最终 URL/重定向/压缩后字节定义；m_webBodyBytes 是返回 body 字符串的字节数（截断后），非网络传输总量、非解压前大小。
- 未接入 `headers`/Content-Type/标题抽取/响应片段展示；失败 HTTP status（如 404 返回 success false 时 handler 不填 status）不会显示，不能从错误文本猜；未做对实际下载最终 URL 的安全展示。
- web_fetch 仅本轮新增；search_content/list_directory 等 stats 仍未填，execute_command/read_file/write diff 既有字段不在本轮改动；`m_factsComplete` 仍未置真。
- 完整 DiffCard、Activity 真实 source/UI、plain、详情分区/复制/滚动锚定、typed warnings/safeInput 仍未做；无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 四、下一步
真实 web_fetch 冒烟/URL 最终地址事实（如可得）；剩余工具 facts；完整 DiffCard 或 Activity 真源/UI、plain、详情。
