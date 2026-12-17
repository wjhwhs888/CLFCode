# UI 界面信息显示优化 — web_fetch 真实 HTTP 404 状态可见性（Round62 smoke35）

- **日期**：2026-12-16（Round62）；v0.13.1 `6af5362`；本轮无生产代码改动，仅补真机边界/文档。
- **依据**：§13.1 web_fetch 可选httpStatus、HTTP非2xx成败由后端outcome决定，UI同时显示真实状态；补Round42只真机200与Round54“失败HTTP/binary/truncated等未真机”的部分缺口。

## 实测
- 默认本地rich/NO_COLOR/verbose off/local deepseek-flash，无临时配置。PowerShell独立 `curl.exe … https://example.com/clf-ui-missing-path-20261216` 返回 **404**。
- CUA真实模型只调用一次`web_fetch`抓该URL→实际工具卡：**`[OK] web_fetch https://example.com/clf-ui-missing-path-20261216 · HTTP 404 · 577 B`**；模型报告状态码404、可以继续。证据 `testCLFCode/ui_test/results/rich-web404-smoke-20261216/`（README+ `web-fetch-http-404-visible.png`）。
- 工具卡显示真实HTTP404及实际接收577B，不冒充200；后端transport success仍为✓，UI没有自行把404改判失败（成败归后端，符合契约）。`/exit`正常、窗口关闭、进程0。

## 边界
- 只真机HTTP404且后端outcome=Success/返回body的非2xx普通响应；后端判Failure的非2xx策略、transport error（无HTTP status应省略）、binary/truncated/redirect finalUrl/title/headers仍不真机。
- 本图compact标题，非详情正文；无新颜色/内容逻辑；无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
