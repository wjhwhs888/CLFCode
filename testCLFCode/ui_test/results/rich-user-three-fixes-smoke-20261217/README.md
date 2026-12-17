# 用户三项修订真实 color-on smoke51（2026-12-17）

- **用户指令**：①默认摘要从8行改4行，8太长；②diff按原先行数处理，行号不要去，还原；③输入框长内容没换行只显示一行`…`，需换行完整可见。
- **构建**：v0.13.1，基线`fa5003a`+本轮三修正（CLFViewTypes/Projector预算测试、Renderer回退diff显示变换、新增CLFInputWrap纯布局+CLFRepl transform软折输入框）；VS18 Debug全量85 targets exit0。启动进程移除继承NO_COLOR取得color-on，无临时配置。临时`ui-numbered-diff-smoke.txt` alpha/beta/gamma经真实edit_file改alpha/BETA/gamma，退出进程0后已删；只关自建smoke51，无关harness窗口未触碰。

## 真机逐项观察
1. **输入框软换行** `input-box-long-text-wraps-3-rows-tail-visible-caret.png`：真实键入256字符长提示（中文+EnglishWords+路径`src/CLFTUI/CLFInputWrap.cpp`+尾部标记`INPUT_TAIL_VISIBLE`+完整命令），**提交前**输入框实际显示为3个显示行，最后一行完整到尾`done。`，真实终端光标条在末尾可见；没有省略号截尾，没有插入真实换行，提交后模型正确理解并执行同一长请求（最终回复done、工具输出10行）。第一行在`Engli`/第二行`shWords`处分字软折，CJK宽字符未劈字节/未错位。
2. **默认摘要4行** `default-command-summary-only-4-lines-6-folded.png`：真实execute_command PowerShell输出LINE-1..LINE-10，完成默认compact实际显示：亮中性动作行`⚙ execute_command …`→绿色`✓ execute_command … · 退出0·215ms·10行`→Muted灰摘要仅`LINE-1`…`LINE-4`→Muted `… +6 行 · Ctrl+O 展开`→done。不再铺8行。
3. **diff还原原行号** `diff-restored-original-numbered-rows-color-preserved.png`：真实edit_file beta→BETA默认compact实际显示亮中性动作、绿色结果、再灰hunk与上下文原文编号、红绿原行号预览：
   ```
   ⚙edit_file ui-numbered-diff-smoke.txt
   ✓ edit_file ui-numbered-diff-smoke.txt · +1 -1 · 1 hunk
       @@ -1 +1 @@
         1   alpha
         2 + BETA
         2 - beta
   edited
   ```
   保留原数字行号（1上下文、2增、2删）与语义色，撤回上一版无行号`+ BETA`。不是full DiffCard，大diff等策略不变。
4. `ctrl-o-full-10-lines-and-numbered-diff.png`：Ctrl+O详细滚动视图实际见完整`stdout (10 行):`LINE-1..10/stderr空/done，以及写diff灰审计摘要`⎿ +1 -1 in1 hunk`+带行号绿加红删，模型思考行；无compact折叠提示。`/exit`正常回PowerShell，窗口关闭，CLFCode进程0。

## 边界
- 真机证明键入/提交长单行显示3行并全文可见；其它宽度、纯中文长串、ASCII边界、光标在行内/软边界/真实换行前后、尾随换行、\r、越界等由纯布局测试；显式Ctrl+N/粘贴多行旧qa输入渲染/选区回归也全部通过。未用真实IME组合窗口/拖选复制软折模式的像素级签认：软折模式自定义显示层不保留FTXUI原生选区反色/内部鼠标框；普通未超宽模式仍原renderer。超长软折没有额外行数上限（与原生显式多行相同可暂增高输入区），未做独立滚动输入框。
- 自动不是正式UI-M/golden/90项回填；历史非UI间歇观察保留，整体目标未完成active。
