# verbose execute_command 短 stdout 去重 — 真实 TUI 复测（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `28a3543` + 本轮 Projector 去重修复。
- **配置/环境**：临时 `%TEMP%` 配置副本仅 `ui.verbose=true`；`CLFCode --config temp` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke19 dedup`；加载后即删 temp。日志 `render_mode=rich color=off activity_bar=on verbose=on`；NO_COLOR；local deepseek-flash；CUA。

## 实际观察
- `verbose-short-stdout-dedup.png`：请求 `请用 execute_command 工具运行 echo hello，并只回复 done。` 真实 execute_command →
  ```
  [OK] execute_command echo hello · 退出 0 · 1 行
    hello
  done
  ```
  短 stdout 只显示一次（compact 内联）；verbose 不再重复 `stdout (1 行): hello` 或空 stderr 分区；也不再回退 raw JSON。`/exit` 正常退出、窗口关闭、temp 已删。
- 对照上批 `rich-details-readable-smoke-20261216/execute-command-stdout-stderr-sections.png` 曾出现 `hello` 两次。
- 自动测试：短 stdout+stderr 空 ⇒ block.lines=`hello`、copyText 空且不回退 raw summary；短 stdout+stderr 非空 ⇒ copyText 仅 `stderr (N 行): ...`（stdout 不重复）；双空仍显示 stdout/stderr 空分区；长/失败 stdout 仍完整分区。

## 边界
- 成功 ≤2 个非空 stdout 行且 stderr 空时，verbose 就只显示既有 compact 内联行，不再显示 stdout 标签/空 stderr 标签（为去重简化）；stderr 非空时仅补 stderr 分区；失败/长 stdout 仍可能已有 compact 诊断与详情重复（本次只修成功短 stdout+near-empty）。真实只复测 echo hello 单行；stderr非空/多行/长输出仅自动。
- 无正式 UI-M/golden/阶段 PASS。
