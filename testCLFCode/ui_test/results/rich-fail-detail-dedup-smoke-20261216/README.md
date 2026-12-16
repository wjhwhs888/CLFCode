# 失败 execute_command 诊断去重 — 真实 verbose TUI 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `41ecc21` + 本轮 Renderer 详情去重。
- **配置/环境**：临时 `%TEMP%` 配置副本仅 `ui.verbose=true`；`CLFCode --config temp` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke21 faildedup`；加载后即删 temp。日志 `render_mode=rich color=off activity_bar=on verbose=on`；NO_COLOR；local deepseek-flash；CUA。

## 实际观察
`failed-command-no-duplicate-diagnostics.png`：请求 `请用 execute_command 工具原样运行：powershell -NoProfile -Command "Write-Output out-line; [Console]::Error.WriteLine('err-line'); exit 2" 。不要调用其他工具，完成后只回复 done。` 模型真实调用 execute_command，命令真实 exit 2并输出 stdout/err：
```
[FAIL] execute_command powershell -NoProfile -Command "Write-Output out-lin... · 退出 2
  stdout (1 行):
  out-line
  stderr (1 行):
  err-line
done
```
- 失败工具标题为 `[FAIL] … 退出 2`；compact 诊断原会先显示 stderr 首行；verbose 详情 stdout/stderr 分区中 `err-line` 只出现一次，无重复诊断；stdout `out-line` 仅在详情出现；无 raw JSON。`/exit` 正常退出；temp 已删。
- 本截图为 smoke22（修 `appendSection` 裁剪上段尾换行后再补一分隔换行），stdout/stderr 段间无多余空行。smoke21 曾见一空行，已修并由 smoke22 复测。

## 边界
- 真实只测失败 exit2、stdout1行/stderr1行；多行/截断/告警混合只自动测试。去重规则是“ToolInvocation detailed/verbose 时，块 lines 中与详情文本行完全相同的行不重复打印”；不同告警保留（自动验证 Warning tone 仍在）。任何非完全相同的重复/近似行不会被删。
- 无正式 UI-M/golden/阶段 PASS。
