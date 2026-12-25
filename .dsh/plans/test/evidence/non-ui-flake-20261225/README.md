# 非 UI 间歇测试治理证据摘要（2026-12-25）

- **最终被测代码**：`f9604c5`（测试/测试 CMake 提交，父提交 `18e8bc3`）；Windows Debug，`v0.13.1`。
- **范围**：全部为自动化测试与 CTest 配置；没有生产代码改动，没有 UI 签收/正式 PASS 回填。
- **原始日志**：本机 `%TEMP%\clf_flake_final_j12_20261225\full_*.log` 与
  `%TEMP%\clf_flake_final_j6_20261225\full_*.log`（未入库，临时目录可被系统清理）。
  下方 TSV 从这些 ctest 原始日志逐轮提取；不是重试成功后的筛选结果。

## 一、最终连续验证（f9604c5）

| 命令 | 轮次 | 通过 | 失败 | 平均 | 范围 |
|---|---:|---:|---:|---:|---:|
| `ctest --test-dir build -C Debug --output-on-failure -j12`（故意超订） | 30 | 30 | 0 | 14.57s | 13.99–15.61s |
| `ctest --test-dir build -C Debug --output-on-failure -j6`（正常门禁） | 10 | 10 | 0 | 14.32s | 14.11–14.68s |

- 每轮均为 **85/85 targets passed，exit 0**；逐轮 exit 与耗时见
  [`final-j12.tsv`](final-j12.tsv)、[`final-j6.tsv`](final-j6.tsv)。
- `qa_CLFAsyncTaskManager` 在最后补上 `wakeCount` 终值断言后另外隔离连续运行 **30/30 exit 0**。
- `cmake --build build --config Debug -j6` exit 0；`.\bin\Debug\CLFCode.exe --version` 输出 `v0.13.1`。

## 二、诊断—修复迭代（同一份 ctest，不同中间工作副本）

| 阶段 | 调度 | 轮次 | 失败轮 | 失败观测 |
|---|---|---:|---:|---|
| 基线诊断压测 | `-j12` | 8 | 5 | `qa_CLFCuaWin32Process` 前台/光标；`qa_CLFCuaClient` 一次 `g_realSlowCharCount==1`；`qa_CLFTerminalEventAdapter` 一次无断言详情 |
| 桌面资源隔离、窗口去激活与首批测试同步修复后 | `-j12` | 10 | 3 | AB-15 `wakeCount==1` 一次；Win32Process 光标断言两次（`GetLastInputInfo` 尚未用于容错前） |
| 继续修 AB-15、Paste 等待等 | `-j12` | 15 | 1 | `qa_CLFPasteCoalescer` P1 `wakes.load()>=1` |
| 修 P1 后 | `-j12` | 20 | 1 | AB-07 `first.load()` |
| 最终 `f9604c5` | `-j12` | 30 | 0 | — |
| 最终 `f9604c5` | `-j6` | 10 | 0 | — |

诊断阶段 8 轮平均 12.36s（12.19–12.64s）；`-j12` 超订让偶发测试同步竞态显著高频。
最终平均墙钟因桌面敏感测试使用同一 `RESOURCE_LOCK`、必须彼此串行而增至约 14–16s；
其余单测仍按 `-jN` 并行，没有把全量测试改成串行。

## 三、关键失败原文摘录（临时原始日志）

1. 抢前台（基线诊断 `full_1.log`）：
   `DIAG foreground before=... after=... title=CLFCuaCapWindow_24`；另一轮标题为
   `CLFCuaCapWindow_51`。`CLFCuaCapWindow_*` 由并行进程的
   `qa_CLFCuaWin32Windows` HT-02 105 个顶层窗口创建，原样式 `WS_POPUP | WS_VISIBLE`。
2. 外部光标输入（基线 `full_2.log`，资源隔离后 `afterfix/full_6.log`、`full_7.log`）：
   `DIAG cursor before=(961,1418) after=(944,1412)`、
   `(3920,71) -> (3922,61)`、`(3108,647) -> (3103,647)`。
   全仓生产/测试搜索未见 CUA helper 调用 `SetCursorPos/SendInput/SetForegroundWindow`。
3. CuaClient（基线 `full_3.log`）：
   `qa_CLFCuaClient.cpp:1595 - test condition: [false]`，tests 30 / asserts 1252，仅此 1 fail；
   同一测试的 `ok.m_ok && ok.m_fromHelper` 与 `sent_utf16_units == 1` 已通过。
   当时没有留下实际 `g_realSlowCharCount` 值；不是已证实的根因。
4. AB-15（`afterfix/full_2.log`）：
   `qa_CLFAsyncTaskManager.cpp:657 - test condition: [false]`，19 tests / 1 fail。
5. Paste P1（`verify/full_13.log`）：
   `qa_CLFPasteCoalescer.cpp:48 - test condition: [false]`，17 tests / 1 fail。
6. AB-07（`verify2/full_10.log`）：
   `qa_CLFAsyncTaskManager.cpp:299 - test condition: [false]`，19 tests / 1 fail。
7. TerminalEventAdapter（基线 `full_2.log`）：Test #73 `***Failed 4.25 sec`，
   该 ctest 捕获文本中没有该二进制的断言行/实际计数；后续 85 轮未再观测到。
