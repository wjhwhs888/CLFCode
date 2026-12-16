# web_fetch 可读详情分区 — 真实 verbose TUI 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `7596eec` + 本轮 web_fetch 详情代码。
- **配置/环境**：临时 `%TEMP%` 配置副本仅 `ui.verbose=true`；`CLFCode --config temp` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke20 webdetail`；加载后即删 temp。日志 `render_mode=rich color=off activity_bar=on verbose=on`；NO_COLOR；local deepseek-flash；CUA。

## 实际观察

`web-fetch-http-body-detail.png`：请求 `请用 web_fetch 工具抓取 https://example.com/ ，不要调用其他工具，完成后只回复 done。` 真实 web_fetch 成功：
```
> 请用 web_fetch 工具抓取 https://example.com/ ，不要调用其他工具，完成后只回复 done。
[OK] web_fetch https://example.com/ · HTTP 200 · 577 B
  http 200
  body (577 B):
  <!doctype html><html lang="en">…（真实 example.com HTML 577B，按宽度折行）…</html>
done
```
- 工具标题后显示 `http 200` 与 `body (577 B):` + 实际已接收 body 文本（HTML 原文按宽度硬换行，净化控制符）。
- **不再显示 raw JSON summary / headers**：标题/详情中没有 `{"success":true,"headers":...}`、无 Set-Cookie 等 header 原文。
- `/exit` 正常退出回 PowerShell、关闭窗口；temp 已删。

## 边界

- 真实只测 example.com HTTP200、非 binary、未截断的 HTML body；body 是原始 HTML 未转可读文本/标题抽取。binary/truncated/empty 只自动测试：不展开二进制正文（`(二进制，省略)`），已截断标注 `(已截断)` 且不伪装完整；headers 一律不进新详情（更保守但非完整 HTTP headers）。`m_webBody` 与 summary 都含 body 的内存成本未测。
- 无正式 UI-M/golden/阶段 PASS。
