# 真实 web_fetch rich 摘要开发者 CUA 冒烟证据（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug，`bin/Debug/CLFCode.exe` v0.13.1；基线 `9946b27`（web_fetch facts/summary 提交），本轮无代码改动。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke7 web`，pwsh 启动；本会话 NO_COLOR 非空 → `render_mode=rich color=off` ASCII `[OK]`；local `deepseek-flash`。
- **操作**：CUA 窗口级 click/typeText/pressKey：`请调用 web_fetch 工具抓取 https://example.com/ ，不要调用其他工具，完成后只回复 done。`
- **实际观察**（`web-fetch-http200.png`）：模型真实调用 `web_fetch`，rich 工具卡一行：
  `[OK] web_fetch https://example.com/ · HTTP 200 · 577 B`
  随后最终答复 `done`；`/exit` 正常退出回 PowerShell、关闭窗口。
- **旁证**：同一时段独立 `curl.exe -sS -L --max-time 15 https://example.com/` exit0，下载文件大小 **577 bytes**（与 rich 卡片实际已接收 body 字节一致）。仅是外部抽样旁证，不替代 app 自身生命周期审计。

## 边界/未验证

- 仅 1 条真实 GET 200、非二进制、未截断、无重定向的 example.com；未真实覆盖 404/5xx、binary/truncated、重定向最终 URL、压缩、需要认证的站点。
- URL 显示为请求参数的安全摘要；本冒烟未验证重定向后的最终 URL（实现未提供），不声称 final URL。
- copyText 仍为净化 summary（含原始 JSON/body），不是网页标题/摘要/Content-Type 专用详情；未按 Ctrl+O 验证网页详情。
- 无正式 UI-M/golden/阶段 PASS。
