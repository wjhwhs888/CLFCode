# rich 工具卡三层呈现真实color-on smoke49（用户确认样式后第一刀）

- **触发**：用户提供 `.dsh/plans/test/screen/预期显示样式与格式.png`并确认“主命令/对号绿色行/下面浅色摘要”方向，接受有预算折叠与Ctrl+O展开建议。
- **构建**：v0.13.1，基线`c4fe8f9` + 本轮三层工具卡/摘要预算生产改动；VS18 Debug全量构建/84 targets通过。默认配置rich/verbose off/autoWake on/local deepseek-flash，**仅在本次启动进程移除继承的NO_COLOR**获得color-on；无临时配置文件。
- **性质**：开发者CUA真机冒烟，非正式UI-M。另有无关harness终端窗口未触碰；仅关闭自建smoke49，CLFCode进程0。

## 真实观察
1. 模型只调用一次 execute_command 运行PowerShell `1..10 | ForEach-Object { Write-Output ("LINE-" + $_) }`，真实产生10个非空行，结束后done。
2. `color-on-main-command-green-result-muted-preview-fold.png`（默认compact，未按Ctrl+O）实际：
   ```
   ⚙ execute_command powershell -NoProfile -Command "1..10 | ForEach-Obje…      ← 明亮中性主命令/动作行
   ✓ execute_command powershell -NoProfile -Command "1..10 | ForEach-Obje… · 退出 0 · 233ms · 10 行   ← 绿色结果行
     LINE-1
     …
     LINE-8                                                                   ← 下方Muted灰浅色摘要
     … +2 行 · Ctrl+O 展开                                                     ← 灰色折叠提示，仅剩2行未铺
   done
   ```
   真实截图像素采样的主要前景色：动作行中性亮灰`#CCCCCC`；结果行绿色RGB(19,161,14)；浅色摘要/折叠提示RGB(118,118,118)灰。符合“主命令→绿色状态→浅色摘要”层级；运行中只显示动作行（同一渲染逻辑，Qt/aSnapshot截图未捕获运行瞬时）。
3. `ctrl-o-full-input-all-ten-lines-no-hint.png`：按Ctrl+O后完整显示主命令/绿色结果行、Muted `输入:`完整命令及`stdout (10 行):` LINE-1…LINE-10、`stderr(0行):(空)`、done；无`… +2行`假折叠，也没有把前8行重复打印。`/exit`退出回PowerShell、CLFCode进程0。

## 边界
- 真机只验证color-on默认命令成功10行→前8行灰预览+2行折叠、Ctrl+O全显；NO_COLOR由自动ASCII动作`[tool]`及已有无色截图/策略覆盖；失败stderr>3折叠、运行中仅动作行、其它工具（read_file等）绿色结果行由自动测试/既有真机配合。未逐项逐工具重新色像素全采样。
- 主命令行仍按安全target/宽度截断（`…`有意摘要），完整命令仅Ctrl+O/verbose `输入:`区；摘要预览只stdout，stderr成功时仍在详情；其它工具浅色摘要未全部扩展（diff/搜索/目录有各自已有预览/摘要）。
- 尚非参考图所有细节（无JSON语法高亮/通用多行命令编号等）；不写阶段PASS。
