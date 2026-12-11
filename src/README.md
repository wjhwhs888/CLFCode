# 源码模块说明

> 更新日期：2026-12-11 | 对应版本：v0.10.1

## 模块与库

| 目录 | 产物 | 说明 |
|------|------|------|
| `CLFTypes/` | `clf_types`（静态库） | 零项目内依赖：事件协议/总线、平台层原语、进程运行器、编码、文本工具、定时器、基础 POD |
| `CLFCore/` | `clf_core`（静态库） | Agent 主循环、工具执行/调度、上下文与窗口、协议适配、会话读写/重放、安全策略、插件管理器、日志 |
| `CLFCapabilities/` | `clf_capabilities`（静态库） | 能力层：FileOps / Diff / FileService 实现 + handler 适配 |
| `CLFNetwork/` | `clf_network`（静态库） | HTTP 传输（cpp-httplib 封装，同步 + SSE 流式）、思考指示器 |
| `CLFPluginApi/` | `clf_plugin_api`（INTERFACE） | 跨 DLL 唯一共享头（C 工厂 + 纯虚接口 + POD 服务表）；禁依赖本目录之外任何项目头 |
| `CLFPlugins/` | 4 个 DLL | 生产插件：`tools.fileops` / `tools.command` / `tools.search` / `tools.web` |
| `CLFTools/` | `clf_tools`（静态库） | 工具实现与注册：core 内建工具、命令/搜索/抓取 handler、插件工具装配 |
| `CLFTUI/` | `clf_tui`（静态库） | 终端 UI（FTXUI 组件树）：Repl/ReplView、输入、滚动、选区、粘贴、命令分发、事件适配器 |
| `main.cpp` | `CLFCode`（可执行） | 组合根：CLI 解析 → 配置 → 日志 → 插件装配 → REPL 启动 |
| `test/` | `qa_*` | Boost.UT 单元/集成测试 + 测试插件（`test/plugins/`） |

## 依赖关系

```
CLFCode (main.cpp)
  ├── clf_tui ──────────► clf_core + ftxui::{screen,dom,component}
  ├── clf_tools ────────► clf_core + clf_capabilities
  ├── clf_core ─────────► clf_types + clf_network + clf_capabilities + clf_plugin_api
  ├── clf_capabilities ─► clf_types
  └── clf_network ──────► clf_types

plugins/*.dll ──────────► clf_plugin_api（仅此一项）
```

约束：依赖单向、无环（ADP）；`clf_plugin_api` 不依赖任何实现库；`CLFTypes` 是叶子层，不得反向依赖。

## 插件约定

- 一个 DLL = 一个能力域；只导出工厂 C 符号，与宿主同一编译链/运行时。
- 新增插件 = 新目录 + 自己的 `CMakeLists.txt`（用 `clf_add_plugin` 模板）+ `CLFPlugins/CMakeLists.txt` 加一行；主 CMake 不随插件增删改动。
- 测试插件输出到 `plugins_test/`，与生产目录隔离（防工具路由错乱）。

## 编码规范

- 文件名：`CLF` 前缀 + 大驼峰（如 `CLFAgentLoop.hpp`）；实现文件与头文件同名（`.cpp` / `.hpp`）
- 类名：`CLF` 前缀 + 大驼峰；成员变量 `m_` 前缀 + 小驼峰；函数小驼峰；宏全大写下划线
- 命名空间：`CLF` / `CLF::CLFCore` / `CLF::CLFTools` / `CLF::CLFTUI` / `CLF::CLFTypes`
- 测试文件：`qa_` 前缀（如 `qa_CLFAgentLoop.cpp`），一个测试 = 一个 target = 同名 `.cpp`，在 `test/CMakeLists.txt` 用 `clf_add_test(<target> <链接库...>)` 注册
- 测试目标统一 C++20（Boost.UT 要求），生产代码 C++17

## 分层红线

- `main.cpp` 只做装配：handler、adapter、注册逻辑归各自模块
- core 不得依赖 tools（工具 handler 经 `CLFTool` 路由表注入）
- 插件 DLL 不得直接引用 core/tools 头文件（只能经 `clf_plugin_api`）
- `CLFEvents.hpp` 的枚举值即协议合同：发布后只能追加，不可重排/删除
