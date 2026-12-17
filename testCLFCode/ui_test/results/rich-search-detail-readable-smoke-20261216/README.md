# Ctrl+O search/list详情明文降噪 + 只读工具输入范围审计 smoke45/46（延长后连续第七批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`9209efd` HEAD + 本轮生产改动。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。
- **观察链路**：先在同批「安全输入扩展」新二进制smoke45里按Ctrl+O，发现search_content详情在输入范围之后仍整段铺handler raw JSON（`\"content\":\"...\\n...\"`转义串/统计尾字段，极噪），保留为修复前证据；随后生产修复search/list详情改读后端已解析明文content，重建后新进程smoke46同请求复测。

## 证据
1. `before-ctrl-o-raw-json-noise.png`（smoke45修复前）：Ctrl+O出现正确三行输入范围`输入: pattern:.../directory:.../fileTypes:...`，但随后是一整段单行自动折行的raw JSON，含`content\"...\\n...`转义与`countsComplete/matchedLineCount/success`尾部噪声；这是真实发现并修复的问题，不删除失败前证据。
2. `default-search-title-only.png`（smoke46修复后默认）：真实模型只调用一次search_content(pattern=CLFActivityHub,directory=src/CLFView,fileTypes=.cpp)，最终只答searched。默认主显示只见该行与`[OK] search_content CLFActivityHub · 18 处命中 · 1 个文件`，**无输入范围/命中原文/raw JSON**，保持降噪。
3. `after-ctrl-o-scope-input-and-readable-hits.png`（修复后Ctrl+O并上滚）：同屏实际可见
   - 标题 `[OK] search_content CLFActivityHub · 18 处命中 · 1 个文件`
   - `输入: pattern: CLFActivityHub` / 对齐续行 `directory: src/CLFView`、`fileTypes: .cpp`
   - 随后逐行明文命中：`CLFActivityHub.cpp:1: // CLFActivityHub.cpp — 只读活动源聚合实现（设计 v1.2 §13.5）`等实际代码行（真实换行/中文/符号，无JSON转义、无raw统计字段）
   /exit正常回PowerShell、窗口F4关闭、CLFCode进程0。

## 边界
- 真机只search_content带pattern/directory/fileTypes；list_directory详情明文由自动Projector/Store/Renderer测试；read_file/list/echo/web_fetch的新safeInput仅自动测试；execute_command完整输入前批已有真机。
- NO_COLOR图未目视灰色；输入/明文详情tone=Muted自动断言。search命中正文仍是不可信数据经既有sanitize，未做语法高亮/Markdown富文本。
- 无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
