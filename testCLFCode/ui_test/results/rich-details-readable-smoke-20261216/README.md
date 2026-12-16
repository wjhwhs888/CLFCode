# V1-C 详情可读分区第二阶段 — 真实 TUI verbose 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；本轮结构化详情代码工作树（基线 `1df4a74`）。
- **配置**：临时 `%TEMP%` 配置副本仅 `ui.verbose=true`，`CLFCode --config temp` 启动于 Windows Terminal 新窗口 `CLFCode UI smoke18 details`；加载后即删 temp。日志 `render_mode=rich color=off activity_bar=on verbose=on`；NO_COLOR 环境；local deepseek-flash；CUA。

## 实际观察

1. `read-file-content-section.png`：真实 `read_file VERSION` →
   ```
   [OK] read_file VERSION:1-1 · 1 行 · 9 B
     content (1 行):
     v0.13.1
   v0.13.1
   ```
   verbose 详情从原始 `{"content":"v0.13.1\n","success":true}` 改为可读 `content (N 行):` + 已净化正文；最终助手仍紧凑一段。**不再显示 raw JSON summary**。
2. `execute-command-stdout-stderr-sections.png`：真实 `execute_command echo hello` →
   ```
   [OK] execute_command echo hello · 退出 0 · 1 行
     hello
     stdout (1 行):
     hello
     stderr (0 行): (空)
   done
   ```
   详情分区显示 stdout/stderr 行数和空状态；**观察：短 stdout 已有 compact 内联行 `hello`，verbose 详情又显示 `stdout (1 行): hello`，同一内容短输出重复一次（噪音，未修）**。`/exit` 正常退出回 PowerShell、关闭窗口，temp 已删。

## 边界

- 当前仅 read_file 成功文本有结构化正文、execute_command 有 stdout/stderr 分区；web_fetch/write diff 仍用原安全 summary/旧预览；其他工具无专属格式。不是最终完整设计详情（无专门输入分区/多字段美化/复制按钮/锚定/逐分区颜色）。
- verbose 只真实两次成功调用；失败命令 stderr非空/大量输出硬换行/截断预算只自动测试或未真机；重复短 stdout 已知。无正式 UI-M/golden/阶段 PASS。
