# list_directory 后端条目数事实 → rich 工具卡摘要（Round62 smoke34）

- **性质**：开发者CUA冒烟，非正式UI-M。
- **构建**：v0.13.1，`f4aa68e` HEAD + Round62 list_directory facts代码；默认本地rich/NO_COLOR/verbose off/autoWake on；local deepseek-flash；无临时配置；Terminal `CLFCode UI smoke34 listfacts`。
- **权威旁证**：PowerShell `@(Get-ChildItem -LiteralPath 'src/CLFView').Count` = **16**（16个`.cpp/.hpp`文件，无子目录）。

## 实际观察
- 真实用户请求模型只调用一次 `list_directory`，path=`src/CLFView`，并回复看到条目数。
- `list-directory-count-16.png`：真实工具卡实际显示 **`[OK] list_directory src/CLFView · 16 项`**，紧接模型最终答复 `entry-count: 16`。计数与PowerShell实际返回目录条目数一致；rich compact仅摘要行，不刷满目录正文（模型仍可从handler结果计数）。`/exit`正常退出回PowerShell、窗口关闭。

## 边界
- 真机只测普通16条文件的现有目录（无子目录混合、空目录、截断、隐藏/权限错误等）；混合DIR/FILE/中文名/空目录0/truncated≥N下界/失败不造均由本轮自动Projector/ToolExecutor测试覆盖，不冒充实机。
- handler `content`数据格式未改、模型可见结果JSON原样；只是ToolExecutor后端解析为结构化`m_listEntryCount/m_listTruncated/m_listCountsComplete`，Projector标题摘要读取。无新色/交互/锚定等；非阶段验收。
