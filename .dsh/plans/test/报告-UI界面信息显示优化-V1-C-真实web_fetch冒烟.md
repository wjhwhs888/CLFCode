# UI 界面信息显示优化 — V1-C 真实 web_fetch rich 摘要开发者 CUA 冒烟

- **日期**：2026-12-16
- **基线**：v0.13.1；提交 `9946b27`（web_fetch facts + projector summary）
- **性质**：开发者端到端冒烟；**不替代正式 UI-M 人工签认/自动化 oracle**。本轮无代码改动。
- **结论**：真实 local `deepseek-flash` → `web_fetch` → rich 工具卡状态 200/实际已接收 577 B 可见生效。

## 一、实际执行

- Windows Terminal 新窗口 `CLFCode UI smoke7 web`，pwsh 启动 `bin\Debug\CLFCode.exe`；NO_COLOR 非空 → rich color off ASCII `[OK]`；local `deepseek-flash`。
- CUA 键入：`请调用 web_fetch 工具抓取 https://example.com/ ，不要调用其他工具，完成后只回复 done。`
- 模型真实调用 `web_fetch`，rich 视图显示 `> …`（截断）→ `[OK] web_fetch https://example.com/ · HTTP 200 · 577 B` → `done`；随后 `/exit` 正常、窗口关闭。截图：`testCLFCode/ui_test/results/rich-web-fetch-smoke-20261216/web-fetch-http200.png` + README.md。
- 同时段独立 `curl.exe -sS -L --max-time 15 https://example.com/` exit0，文件 **577 bytes**，与工具卡实际已接收 body 字节一致（外部抽样旁证）。

## 二、验证了什么

- 上一批自动断言之外，真实的 `web_fetch` handler result JSON 经 `enrichWebFetchFacts` 填入了 HTTP 状态 200 与 body 字节 577，Projector 生成了 `HTTP 200 · 577 B` 标题；URL 参数摘要正确（带尾斜杠）；没有把 raw args JSON 当目标展示，也没有编造未知字段。
- 工具调用完成、最终回答正常、`/exit` 清理正常。

## 三、边界/未做（不宣称）

- 仅 1 条真实 GET 200、非二进制、未截断、无重定向的 example.com；未真实覆盖 404/5xx（且 handler 对 success=false 不填 status，本实现不会显示失败 HTTP 状态）、binary/truncated 标记的实际网络响应、重定向最终地址、压缩、认证站点。
- URL 显示为请求参数安全摘要，不是重定向后的最终 URL；未抓取/展示 header Content-Type、网页标题、响应正文摘要；copyText 仍净化 raw summary JSON/body（受详情预算），Ctrl+O 网页详情未实测。
- 其他工具 facts（search_content/list_directory）、完整 DiffCard、Activity 真实 source/UI、plain、详情分区/复制/滚动锚定、typed warnings/safeInput 仍缺；无正式 UI-M/golden/阶段 PASS；90 项未整体回填。

## 四、下一步

继续其他工具 facts/完整 DiffCard/Activity 真源与 UI/plain/详情，或补真实 web_fetch 失败、二进制、truncated 边界。
