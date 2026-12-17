# web_fetch 非2xx真实HTTP 404状态可见性冒烟（Round62 smoke35）

- **性质**：开发者CUA冒烟，非正式UI-M；本轮无代码改动。
- **构建**：v0.13.1 `6af5362`（含Round62 list facts）；默认本地rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；无临时配置。
- **独立旁证**：`curl.exe -s -o NUL -w '%{http_code}' --max-time 20 https://example.com/clf-ui-missing-path-20261216` = **404**。

## 实际观察
- `web-fetch-http-404-visible.png`：真实CUA请求只调用一次 web_fetch 抓取上述不存在路径→实际工具卡
  `[OK] web_fetch https://example.com/clf-ui-missing-path-20261216 · HTTP 404 · 577 B`
  随后模型报告HTTP状态码404、可以继续。工具卡真实显示HTTP404与实际接收577B；未省略/未伪装成HTTP200，也没有因UI自行判状态而改成✗（outcome由后端transport success决定，UI只并列具体HTTP状态，符合§13.1后端判outcome/UI同时显示真实状态）。
- 仅compact标题，未在本次测Ctrl+O/verbose正文详情；此前Round42 example.com200正文详情仍有效。`/exit`正常回PowerShell、窗口关、进程0。

## 边界
- 只测HTTP404且后端仍标Success/返回body情况；后端判Failure的非2xx（若未来策略）或transport error无HTTP status仍不显示；未真机binary/truncated/redirect/finalUrl/title/headers。无新代码/阶段验收。
