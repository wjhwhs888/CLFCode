# 进度

> 跨会话、跨机器的接手点。阶段变化时更新这里，不要依赖对话记忆。
> 同步自 `.claude/progress.md`（2026-12-11，HEAD `8a4b9d2`）；历史明细以原文件为准。

## 当前阶段

- 主题：多模态图片输入（先行）、subagent（后置）
- 阶段：设计（两份设计稿已定稿，尚未进入实现）
- 状态：等待批准 / 待拍板
- 更新：2026-12-11
- 版本：`v0.10.1`（2026-11-05 已发布）；当前 HEAD `8a4b9d2` 仅为文档提交
- 工作区：`AGENTS.md`、`.dsh/` 已入库（2026-12-14）；活跃计划已复制到 `.dsh/plans/`，原文保留在 `.claude/plans/`

## 下一步

1. 批准 `设计-多模态图片输入.md` v2.2：确认 encoded 预算默认值、`/vision` 是否持久化、子代理图片回传是否二期。
2. 按该设计 §七 步骤 1-9 落多模态：类型/配置 → `CLFImageInput` → `read_file` 图片分支 → executor 注入 → 协议/预算/降级 → 落库恢复 → `/vision` → 全量测试 → 文档。
3. 批准 `设计-subagent机制与实现.md` v3：确认 D4 模型、D5 ESC 级联、D6 用量、D7 保留期、D9 无头模式。
4. 按已定排期先做多模态；subagent S0（回合终态与结构化结果）可并行启动，S1 起须等共享异步任务底座（后台 shell 批）落地。
5. 依次做 subagent S1-S9；执行 A01-A08（`--prompt --record`）与 M01-M10 人工验收，结果回填测试报告。
6. 每步跑 `cmake --build build --config Debug -j6`、`ctest --test-dir build -C Debug --output-on-failure -j6`、`.\bin\Debug\CLFCode.exe --version`；保持可编译、可回退。
7. 完成后更新 CHANGELOG/README，归档设计与测试文档。

## 已完成

1. 工程入库：`AGENTS.md` + `.dsh/`（进度、plans 规范、5 份活跃计划副本）提交并推送；副本补 `状态：draft`、索引与交叉引用（2026-12-14）。
2. 多模态设计 v2.2：源码复核 12 项修正 + 真实 API 步骤 0 竖切 T1-T4 全 200（2026-12-11）。
3. subagent 设计 v3：两轮审查 25 条必须项 + A26 无头模式全部落设计 + L0 触发预演（sys 2/2 触发）（2026-12-11）。
4. 文档同步：`doc/architecture_design.md`、`src/README.md` 对齐 v0.10.1（2026-12-11）。
5. v0.10.1（2026-11-05）：HTTP 415 重复 Content-Type 修复；已发布。
6. v0.10.0（2026-10-14）：事件化重构全阶段（事件总线/会话落库/并发工具/渲染切轨）+ resume 400 修复 + 默认 auto；已发布。
7. v0.9.x（2026-09-23）：中断时效性、命令层、平台层收敛、自问自答双保险；已发布。
8. v0.8.x（2026-09-21/22）：阶段 2 插件化（ABI + FileOps/Command/Search/Web 四域）、启动横幅；已发布。
9. 更早 v0.1.5-v0.7.5 见 `.claude/progress.md` 历史区。

## 进行中

1. 无代码在途；当前只完成设计与文档同步。
2. 多模态与 subagent 都改 `CLFMessage`/Codec/Events；按多模态设计 §4.10、subagent 设计 §十一 串行落地，禁止并行改这三处。

## 待做

1. 多模态：步骤 1-9（设计 §七）；qa I/F/A/P/C/R/E 系列 + 实机断言 content 非空。
2. subagent：共享异步任务底座 → S0-S9；L1 qa（TurnOutcome/Manager/Persistence）+ L2 A01-A08 + L3 M01-M10。
3. 剩余 backlog：跨进程协议/新 UI 占位册激活、E2E 自动化回归、thinking 治理、阶段 3/dsh、平台层 Linux 第二期、安装脚本配置合并（待调研）。

## 验证基线

- v0.10.1 基线记录 `ctest 46/46`；2026-12-11 文档同步后未全量复跑。
- 本轮已实测：CMake configure/build 成功、`qa_CLFPeriodicTimer` 通过、`CLFCode.exe --version` 输出 `v0.10.1`。
- 构建目录 `build/` 为 Visual Studio 18 2026 多配置；测试须带 `-C Debug`。

## 文档关联

| 主题 | 分析 | 设计 | 测试 | 状态 |
|---|---|---|---|---|
| 多模态图片输入 | `.dsh/plans/analysis/分析-多模态图片输入机制调研.md` | `.dsh/plans/design/设计-多模态图片输入.md`（v2.2） | 设计 §六（未单列） | 设计定稿，待批准 |
| subagent | `.dsh/plans/analysis/分析-subagent机制与实现要点.md` | `.dsh/plans/design/设计-subagent机制与实现.md`（v3） | `.dsh/plans/test/测试-subagent-触发场景.md`（计划稿） | 设计定稿，S0 可开工，S1 待底座 |
| 事件化重构 | `.claude/plans/分析/分析-Agent后端服务化与多UI架构.md` | `.claude/plans/设计/归档/归档-事件化重构.md` | 各分册 + qa | v0.10.0 已完成 |
| 插件化阶段 2 | 见设计与进度原档 | `.claude/plans/设计/归档/归档-阶段2-自身插件化设计方案.md` | qa 插件套件 | v0.8.0 已完成 |

## 同步说明

- 本文件是接手摘要，不替代 `.claude/progress.md`；进度事实冲突时以原记录与设计文档为准，规则冲突时以 `AGENTS.md` 为准。
- 本批 5 份活跃文档已复制到 `.dsh/plans/`（analysis/design/test），补 `状态：draft` 并修正交叉引用；原文保留在 `.claude/plans/`，历史归档仍留原处。
