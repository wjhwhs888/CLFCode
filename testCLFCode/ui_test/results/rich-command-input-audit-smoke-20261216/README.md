# execute_command Ctrl+O完整安全输入审计 smoke44（延长后连续第六批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`b814e1f` HEAD + 本轮m_safeInput完整命令/详细输入渲染生产改动；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。

## 真实观察
1. `default-concise-title-and-short-stdout.png`：默认rich只让模型调用一次execute_command，真实运行 `powershell -NoProfile -Command "Start-Sleep -Milliseconds 700; Write-Output INPUT_AUDIT_OK; Write-Output SECOND_LINE"`后只答inspected。默认工具卡标题仍紧凑截断命令：`[OK] execute_command powershell -NoProfile -Command "Start-Sleep -Millise... · 退出 0 · 937ms · 2 行`；短stdout两行INPUT_AUDIT_OK/SECOND_LINE内联，未显示完整的“输入:”审计行，也不刷raw JSON。实际937ms也验证了<1s毫秒格式。
2. `ctrl-o-full-command-input-wrapped.png`：按Ctrl+O后同一卡实际显示原短标题/退出0/937ms/2行、两行stdout，随后完整Muted灰 `输入: powershell -NoProfile -Command "Start-Sleep -Milliseconds 700; Write-Output INPUT_AUDIT_OK; Write-Output SECOND_LINE"`（长行自动在宽度处折行，续行缩进对齐；不再需要靠标题猜测被省略的尾部）。随后inspected及自动展开的思考摘要（前批功能）；无颜色图仅文字，tone自动断言。
3. `/exit`正常回PowerShell，窗口F4关闭，CLFCode进程0。无临时文件/config。证据本目录README+2png。

## 边界
- 真机完整单行长命令（视口自动换行）、成功exit0<1s毫秒/2行stdout；多行命令换行/续行缩进、ESC控制符转可见文本、2KiB上限截断标记、默认/详细/verbose差异由自动测试；未真机verbose=true或多行命令或超长截断。
- 仅execute_command填m_safeInput；subagent prompt仍绝不进safeInput/详情（自动断言空）；CUA/其它工具不填；不显示env、额外header等不存在于command字符串之外的参数。
- 无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
