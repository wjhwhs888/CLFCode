# UI 界面信息显示优化 — `/help` Ctrl+O / F2 快捷键文案自动断言（小补全）

- **日期**：2026-12-16
- **基线**：v0.13.1；`08b2c6c`
- **背景**：前批 `/help` 新增 F2 活动任务提示并真实渲染 `/help`；但截图视口仅到命令段，未视觉确认快捷键段。本轮用已有 M8 `/help` 文本测试补自动断言，源码无功能改动。
- **改动**：`src/test/qa_CLFCommandDispatcher.cpp` M8 增两条断言：
  - `详情        ctrl+o（rich 视图切换紧凑/详细 transcript）`
  - `活动任务    F2（rich 查看/关闭正在运行的子代理与后台任务）`
- **验证**：`qa_CLFCommandDispatcher` **16 tests / 180 asserts PASS**（原178）；全量 `ctest --test-dir build -C Debug --output-on-failure -j6` **84/84 passed，12.03s**，exit0；`--version` v0.13.1。真实 `/help` 屏幕仍未人工滚动到快捷键段视觉确认，仅文本自动覆盖；无阶段验收。
