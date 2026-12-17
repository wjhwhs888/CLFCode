# UI 界面信息显示优化 — Ctrl+O 详细视图 todo_write 人话状态清单（延长后连续第四批）

- **日期**：2026-12-16；v0.13.1；基线`9482d92`；用户重点：主显示区内容丰富度与降噪。
- **依据**：已批准§3.2/§3.5 L1：默认隐藏内部成功簿记降噪；Ctrl+O/verbose应保留可审计的丰富细节。首批实现隐藏后，Ctrl+O只见handler raw JSON（真实smoke38截图），审计保真但可读性差。本轮后端追加规范化todo事实→Projector生成人类可读tone清单，默认仍安静。
- **结论**：成功todo_write的规范化todos（content/status）由ToolExecutor enrich为OutcomeMeta（known/total/最多50项）；Projector成功且known时以`已完成/进行中/待办 · 内容`明细替代raw JSON，分别Success/Warning/Muted；空清单、未知状态、>50提示有界；净化不可信控制符/换行。失败/旧事件/畸形回退原摘要，不改业务/模型JSON/持久化。真机Ctrl+O实际见3项可读状态清单、无raw JSON；默认仍只见答复+底部todo面板。

## 一、生产改动
- `CLFTypes/CLFToolFacts.hpp`：
  - 新 `CLFTodoFactItem{m_content,m_status}`（§3.2详情事实，非自然语言匹配）。
  - `CLFToolOutcomeMeta`追加 `bool m_todoKnown=false; int m_todoTotalCount=-1; std::vector<CLFTodoFactItem> m_todoItems;`（只追加）。
- `CLFCore/CLFToolExecutor.cpp` 新 `enrichTodoWriteFacts(meta,resultJson)`，仅name todo_write且toolOk/outcome Success时：
  - 解析handler已规范化结果JSON `{success:true,todos:[{id,content,status}...]}`；失败/非JSON/缺todos/非数组→保持未知；
  - 略过非对象/空content项；保留content、status（缺省status按handler约定pending仅用于显示事实，未知白名单在Projector显“未知状态”）；
  - `m_todoTotalCount=原数组size`；`m_todoItems`最多前50个有效项；原结果字符串/模型可见JSON/业务todo状态/落库完全不改。
- `CLFView/CLFUiProjector.cpp` onToolFinished：成功且`meta.m_todoKnown`时设detailFromFacts=true（阻止后续ev.summary raw回退），清空原详情后用后端事实生成：
  - total==0→`（空清单）` Muted；
  - completed→`已完成 · <净化后content>` Success；in_progress→`进行中 · …` Warning；pending→`待办 · …` Muted；未知状态→`未知状态 · …` Muted；
  - content用安全标题单行净化（控制字符转可见文本，换行折成空格，不伪造数据行）；
  - total>items数→追加`… 另有 N 项未显示（详情仅保留前 50 项）` Muted；
  - 同时填m_copyText纯文本（同内容无装饰）与m_detailLines tone；默认m_compactHidden仍true，Ctrl+O/verbose通过已有详情渲染显示；旧事件无typed facts继续原文回退。

## 二、自动验证（VS18 Debug v0.13.1）
| 项 | 结果 |
|---|---|
| 全量构建 `cmake --build build --config Debug -j6` | exit0 |
| `qa_CLFToolExecutor.exe`（新增todo事实测试） | **19 tests / 289 asserts PASS**（上一批18/262；+1/+27） |
| `qa_CLFViewRenderer.exe`（新增人话详情/净化/tone/上限测试） | **14 tests / 265 asserts PASS**（上一批13/240；+1/+25） |
| 全量 `ctest --test-dir build -C Debug --output-on-failure -j6` | **84/84 passed，11.85s** exit0 |
| `CLFCode.exe --version` | v0.13.1 exit0 |

断言摘要：
- ToolExecutor：真实格式3项（1 completed、1空content、1 pending）→known=true,total3,items2(去空项)内容/状态正确；原始handler结果字符串逐字相同。51项→total51/items50仅前50。失败success:false/非数组/非JSON→known=false,total-1/items空不造。
- Renderer：typed todo known成功默认compact空；Ctrl+O出现标题+`进行中 · 检查主显示区降噪`/`待办 · …`/`已完成 · 核对精细视图`，tone分别Warning/Muted/Success；包含`\x1B[31m`可见文本而非ESC执行，换行变空格同一数据行，`MUST_NOT_SHOW` raw summary完全未显示，不含`"todos"`；copyText同步可读。空清单显示`（空清单）`；total52/items50显示`… 另有 2 项未显示（详情仅保留前 50 项）`且不泄raw。旧无facts事件回退原测试仍过。

## 三、真实rich CUA smoke42（开发者非正式）
- 默认rich/NO_COLOR/verbose off/autoWake on/local deepseek-flash，无临时配置。真实模型只调用一次todo_write create三项：评估旧详情 completed、展示人话清单 in_progress、收尾 pending；最终只答“清单已更新。”。
- `default-quiet-todo-panel.png`：默认主显示只见请求/答复，无todo工具卡/raw JSON；底部业务面板仍实际显示`任务清单1/3`与三状态。
- `ctrl-o-readable-todo-statuses.png`：Ctrl+O实际显示`[OK] todo_write`+`已完成 · 评估旧详情`/`进行中 · 展示人话清单`/`待办 · 收尾`+最终答复；无raw JSON，todo面板仍在。语义tone由自动断言，NO_COLOR图无色。`/exit`正常回PowerShell、窗口关、进程0。证据`testCLFCode/ui_test/results/rich-todo-detail-readable-smoke-20261216/`（README+2png）。

## 四、边界
- 真机只create三个正常状态安全内容；空清单/ >50项提示/未知状态/控制符/换行/畸形/失败仅自动。NO_COLOR未目视颜色；未真机verbose=true（与Ctrl+O共用详情渲染）。
- 规范结果不含activeForm（handler只返回id/content/status），本轮不显示、不推断；默认业务todo面板仍原有彩色勾/等待符号（legacy控件），不是新View tone范围。其他原始审计文本未二次美化。
- 无正式UI-M/golden/90项整体回填/阶段PASS；整体目标未完成active。
