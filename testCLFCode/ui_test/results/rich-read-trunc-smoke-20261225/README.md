# read_file 截断/总数事实真实 color-on smoke57（2026-12-25）

- **基线**：`e340788`（v0.13.1，截断 diff 提示已入）；本轮代码 `64e98d5`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，30.80s** exit0。
- **启动**：CUA `term.launch()` 自建 Windows Terminal 新窗口，仅该进程移除 NO_COLOR；local deepseek-flash 默认配置；未触碰原隐藏窗口/用户截图。
- **真实数据**：scratch `ui-read-smoke.txt` 由本会话写入，10 行 `READ-LINE-01..10`（130 B）。单行 prompt 要求模型只调用一次 `read_file`，`path=ui-read-smoke.txt`、`offset=1`，不传 `limit`。模型真实调用成功并回复 `READ_TRUNC_SMOKE_DONE`。
- **真机实际标题**（`read-offset-truncated-title-total.png`）：
  ```
  ⚙ read_file ui-read-smoke.txt
  ✓ read_file ui-read-smoke.txt:2-10 · 9 行 · 130 B · 共 10 行 · 已截断
  ```
  实际返回范围 2-10（不是请求的 0 基 offset 本身）、返回 9 行、真实大小130 B；后端推得总数10 > 返回9，明示 `共 10 行 · 已截断`，不冒充读完整文件。动作行/结果绿/compact不内联正文。
- `/exit` 正常回 PowerShell；关闭自建窗口；CLFCode 进程 0；scratch 已删（未提交用户两张未跟踪截图）。

## 自动验证

- `qa_CLFToolExecutor` **21 tests / 360 asserts PASS**（350→+10）：新增 offset=1 仅 offset 读到 EOF→returned4、range2-5、total5、truncated=true；limit=10 但文件5行 returned5<limit→total5、未截断；既有 offset+limit(2==2)仍total未知=-1/truncated=true，out-of-range offset仍total-1。
- `qa_CLFUiProjector` **19 tests / 555 asserts PASS**（553→+2）：truncated无总数→`... · 已截断`；truncated且total5>returned4→`... · 共 5 行 · 已截断`；既有完整读取标题不变。
- `qa_CLFViewRenderer` 22/507 PASS；`qa_CLFViewStore` 13/251 PASS；全量85/85 passed 30.80s；`--version` v0.13.1。

## 边界

- 真机仅 color-on、offset=1 无 limit、10行文件这个确定总数场景；limit-only returned==limit（总数未知）、空文件、越界、大文件只由自动测试/旧测试覆盖。
- 仅 read_file 摘要/事实补全；不改 handler/模型可见 JSON。全局60/多文件、plain、详情复制锚定、typed warnings/safeInput 等仍缺，非阶段 PASS，整体 active。
