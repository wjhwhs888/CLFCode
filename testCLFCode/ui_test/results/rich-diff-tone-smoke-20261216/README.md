# 写操作 diff 详情按后端样式着色 — 真实 verbose+color 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；起始 `f88c327` + 本轮 tone-aware diff 详情代码。
- **配置/环境**：本地配置深拷贝到 `%TEMP%` 临时文件仅设 `ui.color="always"`、`ui.verbose=true`；临时脚本先 `Remove-Item Env:NO_COLOR` 再 `CLFCode --config temp`；于 Windows Terminal 新窗口 `CLFCode UI smoke23 difftone` 启动；加载后即删 config/脚本。日志 `render_mode=rich color=on activity_bar=on verbose=on`。local deepseek-flash；CUA。
- **真实 scratch 文件**：新建 `testCLFCode/ui_test/tmp/ui_diff_tone_smoke.txt`，初始 UTF-8 无 BOM `alpha\nbeta\ngamma\n`；真实 write_file 后读回 `[alpha] [BETA] [gamma]`；验证后删除 scratch 文件与空目录。

## 实际观察

`verbose-color-added-green-removed-red.png`：请求模型只调用一次 `write_file` 把该文件全文覆盖 alpha/BETA/gamma（只改第二行），模型真实调用成功，verbose+color 屏幕：
```
✓ write_file testCLFCode/ui_test/tmp/ui_diff_tone_smoke.txt · +1 -1 · 1 hunk
    ⎿  +1 -1 in 1 hunk
  @@ -1 +1 @@
     1   alpha
     2 + BETA
     2 − beta
done
```
- 标题绿色 ✓；**新增行 `2 + BETA` 为绿色、删除行 `2 − beta` 为红色、context `1 alpha` 与摘要/hunk为灰色/Muted**。对照前批所有详情均 Muted 灰，现由后端 previewDiffLines style 驱动真实 Added/Removed tone。
- 无 raw JSON；`/exit` 正常退出回 PowerShell、关闭窗口；temp config/script 已删。
- 本截图只显示 `+1 -1 · 1 hunk` 小 diff（3行文件改1行），没有阈值折叠/多hunk场景。

## 边界

- 仍为既有后端 32 行预览文本的样式透传（Added/Removed/Context→tone），**非完整 DiffCard**：未实现 24/12/6/60 阈值、head/tail折叠提示、多hunk展开/导航、逐hunk交互、专用复制去装饰、滚动锚定。仅真实小diff；大diff/多hunk/edit_file/delete/binary/CRLF未真机。
- m_detailLines 与 copyText 共用 256KiB/块、8MiB/store预算：超限时清除 tone 行、退化为既有截断纯文本+标记；真实超限未测（自动覆盖）。
- 无正式 UI-M/golden/阶段 PASS。
