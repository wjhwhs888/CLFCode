# subagent 真实集成与 CUA 交互初验（2026-12-16，进行中）

- **代码**：`bfdcfe5`（S4b 同步 --record drain + 长标题子目录修复）；`58e1431` S5 persistence 33 asserts；`44b7a1c` S7 config keys + 系统提示词子代理段。
- **全量自动化**：Debug 构建 exit0；ctest **68/68 passed，11.73s**。
- **真实 API 无头 `--prompt --record`（local config，模型 deepseek-flash）**：模型真实调用 `subagent` → 子代理 `read_file README.md` → 结果返回父级并自动合成下一回合回答（正确报告 **CLFCode**）。日志证据：子任务 tokens≈7859；父会话文件 `header=1, event_log=1, subagent_launch=1, subagent_finish=1, turn=2`，子会话 `header=1, turn=1, event_log=1`。曾发现长标题导致 Windows MAX_PATH 子会话写盘失败；Manager 在路径过长时改用确定性 `subagents/session-<hash>/<taskId>`，重跑成功。
- **CUA 实际交互核验（Windows Terminal 新标签，local deepseek-flash）**：经 CUA 启动 `bin/Debug/CLFCode.exe`，截图确认 FTXUI banner/输入框/底部状态；输入 `/subagent list` 显示“没有正在运行的子任务”；`/subagent off` →“子任务自动唤醒：关”；`/subagent on` →“开了”；`/exit` 正常退出回 PowerShell。CUA 只是测试助手，未修改产品 CUA 配置/Key。
- **仍未完成/不宣称**：A01–A08 全量 `run_e2e.js` 场景与逐项 PASS 回填未执行（仅完成真实只读派发+唤醒 smoke）；S4/S6 的 kill/clear/resume/exit 级联、confirm 激活期、ESC 合成重投等自动/真实交互覆盖未补齐；S7 README/CHANGELOG/config README 文档条目和最终进度回填未齐；未达到“设计与测试完成”与用户签认。
