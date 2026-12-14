<!-- dsh:init:begin -->
# CLFCode

## 项目名与定位

- 项目名：CLFCode（CLI Agent Framework for Code）。
- 定位：本地运行的 AI Coding Agent，C++17/CMake/FTXUI，经 DeepSeek OpenAI 兼容协议驱动文件、命令、搜索、网络工具。

## 构建 / 测试 / 运行

- 配置（来源：README.md；本机 `build/` 为 Visual Studio 18 2026 多配置，已去掉 `-G Ninja`）：`cmake -S . -B build`
- 构建 Debug（来源：README.md；输出目录见 CMakeLists.txt）：`cmake --build build --config Debug -j6`
- 测试（来源：README.md；本机多配置构建须加 `-C Debug`，已实测单测通过）：`ctest --test-dir build -C Debug --output-on-failure -j6`
- 运行（来源：README.md；`bin/Debug/CLFCode.exe` 已实测 `--version`）：`.\bin\Debug\CLFCode.exe`
- 配置 API Key：只写 `config/agent_settings.local.json`（gitignore）；禁止写入受版本控制的文件。

## 开发流程

- 接手任务前，先读 `.dsh/PROGRESS.md` 的「当前阶段」与「下一步」。
- 先分析、再设计、后测试：依次写 `.dsh/plans/analysis/<主题>.md`、`design/<主题>.md`、`test/<主题>.md`，三处文件名保持一致。
- 每份文档首行写 `状态：draft | 已批准 | 已废弃`。
- 分析未批准，禁止进入设计。
- 设计未批准，禁止编码与测试。
- 测试方案未批准，禁止进入实现。
- 归档由人决定：移入 `<阶段>/archive/` 并命名为 `归档-<原名>.md`；只移动文件，禁止改内容。
- 新计划只写 `.dsh/plans/`；`.claude/plans/` 仅作历史只读。
- 门禁与归档细则以 `.dsh/plans/README.md` 为唯一权威。

## 目录约定

- `src/CLFTypes/`、`CLFNetwork/`、`CLFCore/`、`CLFCapabilities/`、`CLFPluginApi/`、`CLFTools/`、`CLFTUI/`、`CLFPlugins/` 按架构分层；依赖方向见 `doc/architecture_design.md`。
- `src/CLFPlugins/<域>/` 一 DLL 一能力域；新增插件 = 新目录 + 自有 `CMakeLists.txt` + `CLFPlugins/CMakeLists.txt` 加一行。
- `src/test/qa_<模块>.cpp` 一测试一 target，经 `clf_add_test` 注册。
- `.dsh/plans/` 存放三阶段计划；`analysis/`、`design/`、`test/` 各含 `archive/`。
- `doc/architecture_design.md` 记架构与目录；`doc/api_interface.md` 记接口；`doc/README.md` 为文档导航。
- `agent协作规范.md` 记 flash/pro 分工、审查门与变更流程；按其中角色边界执行。
- 规则冲突时以 `AGENTS.md` 为准，用户另有约定时从其约定；建议用户将 `CLAUDE.md` 改为只指向 `AGENTS.md` 的指针，禁止自动改写。

## 禁忌

- 禁止修改 `3rdparty/` 内第三方源码；升级另立任务并记录版本。
- 禁止提交 `bin/`、`lib/`、`build/`、`cmake-build-*`、`release/`、`.idea/` 等构建或 IDE 产物。
- 禁止提交 API Key、`config/agent_settings.local.json`、`.claude/settings*.json`。
- 禁止改动 `src/CLFPluginApi/` 的跨 DLL ABI：不得跨边界传 STL、异常、RTTI，不得让该目标依赖目录外项目头。
- 禁止改写 `CLFEvents.hpp` 已有事件枚举值；只允许追加。
- 禁止在顶层关闭 `-Werror`；新增告警豁免须限定到具体 target 或文件并注明原因。
- 禁止在 `main.cpp` 写业务实现；只保留配置加载、依赖装配、REPL 启动。
- 禁止直接编辑 `.dsh/plans/**/archive/` 内容；需修改时先移回原阶段。
- 禁止自动改写 `CLAUDE.md` 或其他 agent 规范文件；只向用户提建议。

## 待确认

- Ninja 配置命令未实测：`ninja` 不在 PATH；CLAUDE.md 只给出 `D:\Program Files\JetBrains\CLion 2026.1.1\bin\ninja`，需确认该文件可直接作为 `CMAKE_MAKE_PROGRAM`。
- `build/` 当前为 Visual Studio 18 2026 多配置，与 README.md 的 `-G Ninja` 不兼容；改走 Ninja 前需确定新的构建目录名。
- 全量 `ctest` 未跑完；仅实测 `qa_CLFPeriodicTimer` 与 `CLFCode.exe --version`。
- 安装、升级、卸载脚本（`install.ps1`、`upgrade.ps1`、`uninstall.ps1`）未在本机执行验证。
<!-- dsh:init:end -->

## 补充约定（手写，init 不修改）

- 推送只推 Gitee：`git push origin master`；GitHub 由 Gitee 镜像自动同步，不单独推 `github`。

## 维护本文件（给 agent）

用户给出零散规范时：改写成祈使句，合并进对应小节，不新增重复条目；合并后删除用户的原始笔记，并回报改了哪几条。
行文：一条一行、可验证；不写背景与理由；命令可复制执行；全文不超过 120 行。
