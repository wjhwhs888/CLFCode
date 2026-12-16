# CLFCode — CLI Agent Framework for Code

本地运行的 AI Coding Agent，Harness 架构，FTXUI 终端 UI。

当前版本：**v0.13.1**（2026-12-16）——热修 `irm .../upgrade.ps1 | iex` 升级后关闭当前 PowerShell 会话的问题；其余功能同 v0.13.0（统一确认与会话内授权、`ask_user_question` 模型提问、CUA 中断取消修复；默认开启图片输入，CUA 模板仅解锁，仍需 `/computer on`）。

## 安装（Windows 10+）

默认使用 Gitee 主入口：

```powershell
irm https://gitee.com/sherlock0923/CLFCode/raw/master/install.ps1 | iex
```

升级（保留配置、会话历史和日志，无需先卸载）：

```powershell
irm https://gitee.com/sherlock0923/CLFCode/raw/master/upgrade.ps1 | iex
```

如果 Gitee raw 无法下载脚本，改用 GitHub 镜像的备用入口：

```powershell
irm https://raw.githubusercontent.com/wjhwhs888/CLFCode/master/install.ps1 | iex
irm https://raw.githubusercontent.com/wjhwhs888/CLFCode/master/upgrade.ps1 | iex
```

脚本取得后，版本查询或发布包下载遇到 Gitee 故障会自动切换 GitHub 镜像：内部通过 GitHub 匿名 REST API 获取版本标签和安装脚本内容，发布包仍从 GitHub Release 直链下载。正常走 Gitee 时不调用 GitHub API；匿名 API 有每小时 60 次限额。首次下载脚本本身仍需上述入口之一可达，若 GitHub raw 也打不开，可直接从 GitHub 发布页手动下载。

从旧版本升级时，安装器以新包自带的 `config/agent_settings.json` 为模板，检查已有的 `config/agent_settings.json` 和 `config/agent_settings.local.json`（后者不存在时不会创建）：只补缺失字段，不覆盖已有值、不删除自定义字段；没有缺失时不重写文件。新增的 `background_command_*`、`subagent_*`、`image_history_rounds`、`computer_use` 等模板字段会补到旧配置中并沿用模板默认值；当前出厂模板默认 `image_input: true`、`computer_use.enabled: true`（旧配置若原本已显式写 `false` 不会被覆盖；字段完全缺失被补入时取新模板值）。`computer_use.enabled` 仅解锁能力，实际 CUA 仍需会话内 `/computer on` 并按确认授权。旧的 `README.md`、`tips.txt` 等说明文件不会被新版覆盖。

卸载：

```powershell
& "$env:USERPROFILE\CLFCode\uninstall.ps1"
```

首次运行前编辑 `%USERPROFILE%\CLFCode\config\agent_settings.json` 填入 API Key。

## 架构

```
src/
├── CLFTypes/         — 基础类型 + ICLFOutput 接口
├── CLFNetwork/       — HTTP 传输 + 思考指示器
├── CLFCore/          — Agent 核心逻辑 (编排/上下文/安全/会话/插件管理器)
├── CLFCapabilities/  — 能力层 (FileOps/Diff，阶段 2 插件化迁移单元)
├── CLFPluginApi/     — 插件 ABI (跨 DLL 共享接口，禁依赖其目录之外)
├── CLFTools/         — 工具实现 (文件/命令/搜索/网络)
├── CLFTUI/            — 终端 UI (FTXUI 组件树)
├── main.cpp          — 组合根 (依赖注入)
└── test/             — 单元测试 (含测试插件 plugins/)
```

依赖方向：`clf_tools → clf_core → clf_capabilities → clf_types`；`clf_ui → clf_core`；`clf_network` 独立；`clf_plugin_api` 为接口目标（插件与宿主共享）；`main` 组装（无环依赖）

## 依赖

- **编译器**: MSVC 2022+ / GCC 15+ / Clang 20+（C++17）
- **构建工具**: CMake 3.20+ / Ninja
- **第三方库**（在 `3rdparty/` 或 `FetchContent`）:
  - [cpp-httplib](https://github.com/yhirose/cpp-httplib) — HTTP/HTTPS 客户端
  - [nlohmann/json](https://github.com/nlohmann/json) — JSON 解析
  - [FTXUI](https://github.com/ArthurSonzogni/FTXUI) v7.0.0 — 终端 UI 框架
  - [Boost.UT](https://github.com/boost-ext/ut) — 单元测试

## 快速开始

```bash
# 配置
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -G Ninja

# 编译 (限制并行防 OOM)
cmake --build build -j6

# 运行
./bin/Debug/CLFCode

# 测试
ctest --test-dir build --output-on-failure -j6
```

## 快捷键

| 功能 | 快捷键 |
|------|--------|
| 提交输入 | `Enter` / `Ctrl+D` |
| 换行 | `Ctrl+N` |
| 粘贴 | `Ctrl+V` / `Shift+右键`（多行原样插入输入框） |
| 选区复制 | 鼠标左键拖选（松手自动复制，换行与原文一致） |
| 取消拖选 | 拖选时 `Esc` |
| 中断 Agent | `Esc`（单击，中断后回显上次输入）/ `Ctrl+C`（运行中；空闲时无动作） |
| 退出程序 | `Esc Esc`（空闲时双击） |
| 切换安全模式 | `Shift+Tab` |
| 历史导航 | `↑` / `↓`（首行↑翻历史，尾行↓回草稿） |
| 滚动内容 | 鼠标滚轮 / `PgUp` / `PgDn` / `Home` / `End` |
| 确认弹窗 | `← →` 选择 / `Enter` 确认或返回 / `Esc` 返回 |

## 后台命令（后台 shell）

模型可用 `run_command_background({"command":"…","cwd":"…"})` 启动 dev server、watch、长构建等后台命令：工具立即返回 `job-xxxxxxxx`，不阻塞当前回合；原前台 `execute_command` 行为不变。后台命令仍是 `Command` 风险，走与前台相同的安全模式/确认/cwd 边界。

- 完成或失败后默认自动唤醒一个新回合处理结果通知；`/background off` 暂停自动唤醒（结果排队到下次用户输入），`/background on` 恢复，`/background list` 查看运行中任务，`/background kill <id|all>` 取消。`Esc` 只中断当前回合，不杀后台任务；`/clear`、`/resume`、`/exit` 会级联取消/清理。
- 后台任务独立于单次命令超时（`agent.background_command_max_runtime_sec`，默认 `0` 不自动超时）；并发上限、输出上限、通知上限与自动唤醒默认见 `config/README.md` 的 `background_command_*` 配置。
- 任务结束后输出按上限保留头尾摘要用于模型通知；完整 stdout/stderr 不写入会话文件。启动/结束记录写入父会话 jsonl；崩溃后 `/resume` 会提示运行期中断的任务结果不可信，已交付通知不会重复注入。

## 子代理（subagent）

模型可用 `subagent({"description":"…","prompt":"…"})` 把自包含的只读探索/审查任务派给独立上下文的子代理，立即返回 `sub-xxxxxxxx`，不等待结果；结果默认以系统通知自动唤醒下一回合（`/subagent on|off` 控制，`list` 查看运行中与最近完成任务，`kill <id|all>` 取消）。子代理继承当前安全模式与视觉开关，无 UI、确认一律拒绝并记日志；最多同时 2 个、默认不允许孙代理、结果默认 4000 字符上限，可用 `agent.subagent_*` 配置。子会话文件在 `doc/contextHistory/subagents/<父会话>/<taskId>/`；`/clear` `/resume` `/exit` 会级联取消/清理；`--prompt --record` 无头模式自动 drain 派发、通知与合成回答。用户要求审查/分析 3 个及以上文件时，默认触发引导要求模型优先派发子代理而不是自己逐个读。

发布验收证据：v0.12.0 subagent L1 `ctest` 69/69、L2 真实 API A01–A08 **8/8 PASS**、L3/M01–M11 CUA/用户签认；v0.13.0 统一确认 `ctest` **72/72 PASS**、真实 local FTXUI/CUA/多模态实测与用户签认（报告见 `.dsh/plans/test/archive/`，原始证据保留 `testCLFCode/subagent_test/`、`testCLFCode/consent_test/`）；v0.13.1 升级脚本热修在 Windows PowerShell 5.1 隔离环境验证成功升级、已是最新、exe 被占用失败三条路径均不再关闭宿主会话。

## 确认与模型提问

- 需要你确认时底部会显示系统确认条（如 CUA 五类动作、危险命令、`web_fetch POST`、编辑模式写文件/命令）。可会话授权的类型提供 `本次允许`、`确认，本会话此类不再询问`、`拒绝`；只需本次时选择第一项，按 `Esc/Ctrl+C` 中断本轮并取消在途 CUA 尝试（确认条中按 `Esc` 等同拒绝并中断，当前窗口 token 会被拉黑；稍后需重新列窗口）；`F12` 保留纯 CUA Cancel 语义（不拉黑 token、不中断整个回合）。选择“本会话此类不再询问”后同类同窗口（CUA）或同类型动作不再弹确认，但仍检查安全门。
- 授权只存当前会话内存，不写配置；`/computer off`、`/clear`、`/resume`、`/exit` 任一执行会清空全部确认授权。`/computer trusts` 查看当前授权，`/computer reset` 清空授权但不关闭 CUA。
- `ask_user_question` 让模型向你提结构化问题：可用方向键选择/`Space` 多选或取消/`Enter` 提交；有选项时末尾 `Chat about this…` 可自行输入，无选项时直接输入回答（`Esc` 取消提问，不影响整个回合）。模型提问不会产生或消耗权限授权。

## 设计文档

详见 `.dsh/plans/`（已完成主题归档在 `.dsh/plans/*/archive/`）。

## 进度

详见 `.dsh/PROGRESS.md`。
