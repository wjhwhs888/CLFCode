# execute_command 默认主显示耗时信息 smoke43（延长后连续第五批）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1；`5eef741` HEAD + 本轮execute_command耗时标题生产改动；VS18 Debug全量构建/84 targets通过。默认本地rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash；无临时配置。

## 真实观察
- 真实用户请求模型只调用一次execute_command，参数为 `powershell -NoProfile -Command "Start-Sleep -Milliseconds 1200; Write-Output TIMING_OK"`，不要调用其他工具，完成后只回复timed。模型按约调用，最终答timed。
- `command-title-exit-duration-lines.png`：**默认rich、未开verbose/Ctrl+O**，主显示实际显示
  `[OK] execute_command powershell -NoProfile -Command "Start-Sleep -Millise... · 退出 0 · 1.4s · 1 行`
  下一行短 stdout 实际 `TIMING_OK`，随后最终答复`timed`。标题从原来只有命令摘要/退出/行数，新增由后端实测的紧凑耗时 **1.4s**（命令真实Sleep1.2s+启动开销，合理）；长命令仍按宽度截断，高信号退出码/耗时/行数靠后仍可见。
- `/exit`正常回PowerShell，窗口F4关闭，CLFCode进程0。无临时文件/无临时config。证据本目录README+1png。

## 边界
- 真机成功exit0、>1s一位小数秒、1行短stdout；毫秒<1s、分钟级、失败exit2耗时、耗时未知-1不造、无退出码等仅自动投影/渲染测试，不冒充实机；未对计时精度/硬件抖动做基准，只显示后端已有duration事实。
- 本轮只给execute_command标题加耗时（设计§3.2明确命令摘要字段）；其它工具是否加耗时未改。无正式UI-M/golden/90项回填/阶段PASS；整体目标未完成active。
