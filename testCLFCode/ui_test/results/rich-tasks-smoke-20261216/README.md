# `/tasks` 只读命令真实 subagent rich UI 开发者 CUA 冒烟（2026-12-16）

- **性质**：开发者自动/手工冒烟，非正式 UI-M 人工签认。
- **构建**：Windows Debug `bin/Debug/CLFCode.exe` v0.13.1；`/tasks` 接线工作树（基线 `133dd2e`）。
- **终端**：Windows Terminal 新窗口 `CLFCode UI smoke9 tasks`，NO_COLOR 非空 → rich color off ASCII；local `deepseek-flash`；全部 CUA 操作。

## 截图顺序与实际观察

1. `tasks-empty.png`：启动后输入 `/tasks` → 输出 `没有正在运行的任务`。
2. 键入请求：`请立刻调用 subagent 工具一次：description 用 "taskscheck"，prompt 写 "请用 execute_command 运行 Start-Sleep -Seconds 10，然后只回复 done。" 派发后立即只回复 dispatched，不要自己执行其他工具。` 约5秒后：rich 视图底部出现青色 ActivityBar **`⚡ 子代理 1  F2 查看`**；父回合 `dispatched` 完成但任务仍 active。
3. `tasks-active.png`：活跃期间执行 `/tasks` → 实际输出一行 **`taskscheck · 运行中 · 7s`**；ActivityBar 仍在，未取消任务/未改计数。
4. 等待子代理实际完成（约12秒，8012 tok）：既有完成通知 `↳ 子任务 taskscheck 完成（12s · 8012 tok）` 与 autoWake 父最终答复出现；ActivityBar 自动消失。
5. `tasks-after-completion.png`：完成后再次 `/tasks` → 又输出 `没有正在运行的任务`；无 ActivityBar。
6. `/exit` 正常退出回 PowerShell、关闭窗口。

## 观察到的局限（未修，不宣称 UI-M）

- **命令输出仍写 legacy 基础内容缓冲**：rich `contentSnapshot` 先基础后 view，导致 `/tasks` 行（空态/活跃/完成后再空）显示在 rich 对话转录的上方，而非按时间顺序出现在命令输入之后。截图可见此混排观感问题；这是 rich 接线以来已知的 legacy 直写限制，本次未改命令输出通道。功能（只读投影/计数正确/完成移除）仍由真实执行证实，不把 UX 混排列 PASS。
- 仅 1 个真实子代理；未真机 `/tasks` 多 active 排序/8行溢出/`… 另有 N 项`（纯函数/自动命令测试覆盖9项）。命令输出无色/plain 未验证；无 `/tasks` 自动刷新（需再次输入命令）。
- ActivityBar/F2 早前已另证；`/tasks` 只读，不主动 pump Hub？读取的是 UI 主线程上一次已接受快照；本例 active 行与 bar 一致。若脱离 UI 主线程直接调用 dispatcher 需自己保证 provider 快照最新（当前仅 Repl UI 主线程消费）。
