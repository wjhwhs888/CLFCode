# 写操作 create/update 事实真实 color-on smoke53（2026-12-25）

- **基线**：`6dce832`（v0.13.1，大 diff 折叠第一阶段已入）；本轮代码 `d84d35b`。VS18 Debug 构建 exit0；全量 ctest **85/85 passed，12.33s** exit0。
- **启动**：CUA `term.launch()` 新建自建 Windows PowerShell 窗口；仅该进程移除 `NO_COLOR`；`.\bin\Debug\CLFCode.exe` 默认 local `deepseek-flash`、无临时配置；未触碰用户已有窗口（原有隐藏 WT 窗口 id 4524276 未操作）。
- **真实操作**：单行真实 prompt 要求只使用 `write_file` 完成两件事：新建 `ui-create-smoke.txt`（仅 `NEW-CREATE-A`、`NEW-CREATE-B` 两行）；新建 `ui-empty-smoke.txt`（content 必须为空字符串）。模型真实两次调用 `write_file`，回复 `CREATE_SMOKE_DONE`。随后真实 prompt 要求再次用 `write_file` 更新已存在 `ui-create-smoke.txt` 为 `NEW-CREATE-A`/`NEW-CREATE-C`，模型真实调用，回复 `UPDATE_SMOKE_DONE`。

## 真机观察

1. `create-two-lines-and-empty-file-titles.png`
   ```
   ⚙ write_file ui-create-smoke.txt
   ✓ 新建 ui-create-smoke.txt · +2 -0 · 1 hunk
       @@ -1 +1 @@
         1 + NEW-CREATE-A
         2 + NEW-CREATE-B
   ⚙ write_file ui-empty-smoke.txt
   ✓ 新建 ui-empty-smoke.txt · 空文件
   ```
   新建成功结果行用「新建」而非工具名，两侧动作行仍为真实 `write_file`；2 行新建小 diff 仍按原阈值显示原行号与绿 Added；新建空文件显示 `· 空文件`，无伪造 `+0 -0`/`0 hunk`。
2. `update-existing-keeps-write_file-title.png`：已有文件再次 `write_file` 更新默认显示 `✓ write_file ui-create-smoke.txt · +1 -1 · 1 hunk` 与上下文 `1   NEW-CREATE-A`、绿 `2 + NEW-CREATE-C`、红 `2 - NEW-CREATE-B`；没有误称「新建」。
3. 退出前 PowerShell 读回：`ui-create-smoke.txt` 26 字节内容为 `NEW-CREATE-A\nNEW-CREATE-C\n`；`ui-empty-smoke.txt` 0 字节。`/exit` 返回 PowerShell后关闭自建窗口；CLFCode 进程 0；两份 scratch 已删除，未提交用户两张未跟踪截图。

## 边界

- 真机仅 color-on、单 hunk 新建（2行/空）与 1 行更新；`update` 旧文件非空/覆盖为空、写回同内容、失败/取消等由自动测试/未逐一真机。
- 当前文件插件无删除工具，delete 与 binary DiffCard 未实现/未真机；只做了设计 §13.2 的 create/空文件语义。全局 60/多文件预算、完整 DiffCard/plain/详情复制锚定仍未完成，非阶段 PASS。
