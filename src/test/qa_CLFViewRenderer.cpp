// qa_CLFViewRenderer.cpp — UI V1-C 纯文本视图渲染器（紧凑/详细/宽度/ASCII/tone）
// 覆盖设计 §3.1–§3.4/§13.7 的布局纯函数；尚未接 Repl/FTXUI/Ctrl+O/活动条。

#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFTUI/CLFViewRenderer.hpp"
#include "CLFTUI/CLFViewStore.hpp"
#include "CLFTypes/CLFEvents.hpp"
#include "CLFView/CLFUiProjector.hpp"
#include "CLFView/CLFSubagentNoticeView.hpp"
#include "CLFView/CLFViewText.hpp"

using namespace boost::ut;
using CLF::CLFTUI::CLFViewRenderer;
using CLF::CLFTUI::CLFViewRenderOptions;
using CLF::CLFTUI::CLFViewRenderedLine;
using CLF::CLFTUI::CLFViewStore;
using CLF::CLFTUI::shouldRenderThinkingRows;
using CLF::CLFTUI::shouldExpandThinkingLines;
using CLF::CLFView::CLFUiProjector;
using CLF::CLFView::CLFViewBlock;
using CLF::CLFView::CLFViewBlockKind;
using CLF::CLFView::CLFViewBlockStatus;
using CLF::CLFView::CLFViewEvent;
using CLF::CLFView::CLFViewLine;
using CLF::CLFView::CLFViewTone;
using CLF::CLFView::CLFViewText;
using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventType;
using CLF::CLFTypes::CLFToolOutcome;
using CLF::CLFTypes::CLFToolOutcomeMeta;

namespace {

std::string joinLines(const std::vector<CLFViewRenderedLine>& lines) {
    std::string s;
    for (const auto& l : lines) s += l.m_text + "\n";
    return s;
}

CLFAgentEvent turnStarted(const std::string& turnId, const std::string& text) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::TurnStarted; ev.m_turnId = turnId; ev.m_text = text;
    return ev;
}
CLFAgentEvent contentDelta(const std::string& turnId, const std::string& text) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::ContentDelta; ev.m_turnId = turnId; ev.m_text = text;
    return ev;
}
CLFAgentEvent turnFinished(const std::string& turnId, const std::string& text) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::TurnFinished; ev.m_turnId = turnId; ev.m_text = text;
    return ev;
}
CLFAgentEvent turnFailed(const std::string& turnId, const std::string& errorText) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::TurnFailed; ev.m_turnId = turnId; ev.m_errorText = errorText;
    return ev;
}
CLFAgentEvent toolStarted(const std::string& turnId, const std::string& callId,
                          const std::string& name, const std::string& preview) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::ToolStarted; ev.m_turnId = turnId; ev.m_callId = callId;
    ev.m_name = name; ev.m_argsPreview = preview;
    return ev;
}
CLFAgentEvent toolFinished(const std::string& turnId, const std::string& callId,
                           const std::string& name, CLFToolOutcome outcome,
                           const std::string& reason = std::string()) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::ToolFinished; ev.m_turnId = turnId; ev.m_callId = callId;
    ev.m_name = name; ev.m_ok = outcome == CLFToolOutcome::Success;
    CLFToolOutcomeMeta meta; meta.m_outcome = outcome; meta.m_durationMs = 5;
    if (!reason.empty()) meta.m_reason = reason;
    ev.m_toolOutcome = meta;
    return ev;
}

void projectInto(CLFViewStore& store, CLFUiProjector& p, const CLFAgentEvent& ev) {
    for (const auto& e : p.project(ev)) expect(store.apply(e));
}

} // anonymous namespace

const boost::ut::suite<"CLFViewRenderer"> tests = [] {
    "空视图 → 无行"_test = [] {
        CLFViewStore store;
        CLFViewRenderOptions opt;
        expect(CLFViewRenderer::render(store, opt).empty());
        expect(CLFViewRenderer::render(std::vector<CLFViewBlock>{}, opt).empty());
    };

    "用户/助手/工具卡纯文本布局：❯ 前缀、正文原样、工具标题+附加行缩进、tone"_test = [] {
        CLFViewStore store;
        CLFUiProjector p;
        projectInto(store, p, turnStarted("t1", "你好"));
        projectInto(store, p, contentDelta("t1", "回答"));
        projectInto(store, p, turnFinished("t1", "回答\n第二行"));
        auto v = CLFViewRenderer::render(store, CLFViewRenderOptions{80, false, false});
        expect(v.size() == 3_ul);
        expect(v[0].m_text == std::string("❯ 你好"));
        expect(v[0].m_tone == CLFViewTone::Normal);
        expect(v[1].m_text == std::string("回答"));
        expect(v[2].m_text == std::string("第二行"));
        expect(v[1].m_tone == CLFViewTone::Normal);

        // 工具成功（typed read_file 摘要）+ 失败（typed reason 附加行缩进两格）
        CLFViewStore s2;
        CLFUiProjector p2;
        p2.project(toolStarted("t2", "c1", "read_file", "a.txt"));
        CLFAgentEvent done = toolFinished("t2", "c1", "read_file", CLFToolOutcome::Success);
        done.m_toolOutcome->m_readStartLine = 1;
        done.m_toolOutcome->m_readEndLine = 2;
        done.m_toolOutcome->m_readReturnedLineCount = 2;
        done.m_toolOutcome->m_readSizeBytes = 10;
        for (const auto& e : p2.project(done)) expect(s2.apply(e));
        auto tv = CLFViewRenderer::render(s2, CLFViewRenderOptions{80, false, false});
        // 用户确认样式：主命令/动作行（中性）在上，绿色结果行在下。
        expect(tv.size() == 2_ul);
        expect(tv[0].m_text == std::string("⚙ read_file a.txt"));
        expect(tv[0].m_tone == CLFViewTone::Normal);
        expect(tv[1].m_text == std::string("✓ read_file a.txt:1-2 · 2 行 · 10 B · 5ms"));
        expect(tv[1].m_tone == CLFViewTone::Success);

        CLFViewStore s3;
        CLFUiProjector p3;
        p3.project(toolStarted("t3", "c2", "some_tool", "target"));
        for (const auto& e : p3.project(
                 toolFinished("t3", "c2", "some_tool", CLFToolOutcome::Failure, "boom\nsecond"))) {
            expect(s3.apply(e));
        }
        auto fv = CLFViewRenderer::render(s3, CLFViewRenderOptions{80, false, false});
        expect(fv.size() == 4_ul);
        expect(fv[0].m_text == std::string("⚙ some_tool target") && fv[0].m_tone == CLFViewTone::Normal);
        expect(fv[1].m_text == std::string("✗ some_tool target · 5ms") && fv[1].m_tone == CLFViewTone::Error);
        expect(fv[2].m_text == std::string("  boom"));
        expect(fv[3].m_text == std::string("  second"));
        expect(fv[2].m_tone == CLFViewTone::Error && fv[3].m_tone == CLFViewTone::Error);
    };

    "状态→tone 与 ASCII fallback：✓→[OK] ✗→[FAIL] ⏹→[STOP] ↗→[sent-unverified] ◐→[partial]"_test = [] {
        auto make = [](CLFViewBlockStatus status, const std::string& title) {
            CLFViewBlock b;
            b.m_kind = CLFViewBlockKind::ToolInvocation;
            b.m_status = status;
            b.m_title = title;
            return std::vector<CLFViewBlock>{b};
        };
        CLFViewRenderOptions opt; opt.m_width = 80; opt.m_asciiSymbols = true;
        auto ok = CLFViewRenderer::render(make(CLFViewBlockStatus::Ok, "✓ done"), opt);
        expect(ok.size() == 1_ul && ok[0].m_text == std::string("[OK] done"));
        expect(ok[0].m_tone == CLFViewTone::Success);
        auto fail = CLFViewRenderer::render(make(CLFViewBlockStatus::Failed, "✗ boom"), opt);
        expect(fail.size() == 1_ul && fail[0].m_text == std::string("[FAIL] boom"));
        expect(fail[0].m_tone == CLFViewTone::Error);
        auto stop = CLFViewRenderer::render(make(CLFViewBlockStatus::Cancelled, "⏹ stop"), opt);
        expect(stop.size() == 1_ul && stop[0].m_text == std::string("[STOP] stop"));
        expect(stop[0].m_tone == CLFViewTone::Warning);
        auto sent = CLFViewRenderer::render(make(CLFViewBlockStatus::DispatchedUnverified, "↗ sent"), opt);
        expect(sent.size() == 1_ul && sent[0].m_text == std::string("[sent-unverified] sent"));
        expect(sent[0].m_tone == CLFViewTone::Warning);
        auto part = CLFViewRenderer::render(make(CLFViewBlockStatus::Partial, "◐ part"), opt);
        expect(part.size() == 1_ul && part[0].m_text == std::string("[partial] part"));
        expect(part[0].m_tone == CLFViewTone::Warning);
        auto unc = CLFViewRenderer::render(make(CLFViewBlockStatus::Uncertain, "? uncertain"), opt);
        expect(unc.size() == 1_ul && unc[0].m_text == std::string("? uncertain"));
        expect(unc[0].m_tone == CLFViewTone::Warning);
        auto run = CLFViewRenderer::render(make(CLFViewBlockStatus::Running, "⋯ running"), opt);
        expect(run.size() == 1_ul && run[0].m_tone == CLFViewTone::Normal);

        // Unicode 模式保留 glyph；用户 ASCII 前缀 >
        CLFViewRenderOptions unicode; unicode.m_width = 80;
        auto uok = CLFViewRenderer::render(make(CLFViewBlockStatus::Ok, "✓ done"), unicode);
        expect(uok.size() == 1_ul && uok[0].m_text == std::string("✓ done"));

        CLFViewBlock user;
        user.m_kind = CLFViewBlockKind::User; user.m_status = CLFViewBlockStatus::Ok;
        user.m_lines.push_back(CLFViewLine{"hi", CLFViewTone::Normal});
        auto uv = CLFViewRenderer::render(std::vector<CLFViewBlock>{user}, opt);
        expect(uv.size() == 1_ul && uv[0].m_text == std::string("> hi"));
        CLFViewRenderOptions uniUser = unicode;
        uv = CLFViewRenderer::render(std::vector<CLFViewBlock>{user}, uniUser);
        expect(uv.size() == 1_ul && uv[0].m_text == std::string("❯ hi"));
    };

    "默认宽度20/40/80：助手正文自动换行不丢尾，用户/工具/失败行仍单行≤宽不劈 UTF-8"_test = [] {
        CLFViewStore store;
        CLFUiProjector p;
        projectInto(store, p, turnStarted("tw", "abcdefghijklmnopqrstuvwxyz0123456789 中文中文中文"));
        projectInto(store, p, contentDelta("tw", "中文很长的回答abcdefghijklmnopqrstuvwxyz0123456789"));
        projectInto(store, p, toolStarted("tw", "cw", "execute_command", "echo abcdefghijklmnopqrstuvwxyz0123456789"));
        for (const auto& e : p.project(turnFailed("tw", "err-abcdefghijklmnopqrstuvwxyz0123456789"))) {
            expect(store.apply(e));
        }
        for (int w : {20, 40, 80}) {
            CLFViewRenderOptions opt; opt.m_width = w; opt.m_detailed = false;
            auto lines = CLFViewRenderer::render(store, opt);
            expect(!lines.empty());
            std::string assistantJoined;
            for (const auto& line : lines) {
                expect(CLFViewText::displayWidth(line.m_text) <= w);
                if (line.m_tone == CLFViewTone::Normal
                    && line.m_text.rfind("❯ ", 0) != 0 && line.m_text.rfind("⚙ ", 0) != 0
                    && line.m_text.rfind("[tool] ", 0) != 0 && line.m_text.rfind("⋯ ", 0) != 0)
                    assistantJoined += line.m_text;
            }
            // 助手正文（主体）默认compact也完整换行，即使窄到20列也不截尾。
            expect(assistantJoined == std::string("中文很长的回答abcdefghijklmnopqrstuvwxyz0123456789"));
            // 用户/工具/失败摘要保持单行省略（长内容）
            bool sawEllipsis = false;
            for (const auto& line : lines) {
                if (line.m_text.find("…") != std::string::npos) sawEllipsis = true;
            }
            if (w <= 40) expect(sawEllipsis);
        }
    };

    "助手正文默认compact及detailed均按宽度完整换行不丢尾；用户详细续行对齐；工具copyText仅详细展开"_test = [] {
        const std::string longAnswer = "0123456789abcdefghij中文中文0123456789ABCDEFGHIJ";
        CLFViewStore store;
        CLFUiProjector p;
        projectInto(store, p, turnStarted("td", "u"));
        projectInto(store, p, contentDelta("td", longAnswer));
        projectInto(store, p, turnFinished("td", longAnswer));

        CLFViewRenderOptions compact; compact.m_width = 20; compact.m_detailed = false;
        const auto cv = CLFViewRenderer::render(store, compact);
        std::string compactAssistant;
        for (const auto& line : cv) {
            expect(CLFViewText::displayWidth(line.m_text) <= 20);
            if (line.m_tone == CLFViewTone::Normal && line.m_text.rfind("❯", 0) != 0)
                compactAssistant += line.m_text;
        }
        expect(cv.size() > 1_ul);   // 确实发生多行自动换行，而非一段超宽
        expect(compactAssistant == longAnswer);   // 默认compact不再截断助手正文
        expect(compactAssistant.find("ABCDEFGHIJ") != std::string::npos);

        CLFViewRenderOptions detailed; detailed.m_width = 20; detailed.m_detailed = true;
        const auto dv = CLFViewRenderer::render(store, detailed);
        std::string joined;
        bool foundAnswerLine = false;
        for (const auto& line : dv) {
            expect(CLFViewText::displayWidth(line.m_text) <= 20);
            if (line.m_text.rfind("❯", 0) == 0) continue;
            if (line.m_tone == CLFViewTone::Normal && line.m_text.rfind("  ", 0) != 0) {
                joined += line.m_text;
                foundAnswerLine = true;
            }
        }
        expect(foundAnswerLine);
        expect(joined == longAnswer);   // final 全文替换流式预览后仅一份，换行拼接无损
        expect(joined.find("ABCDEFGHIJ") != std::string::npos);

        // 用户详细换行：续行前缀空格与 ❯ 前缀同宽
        CLFViewStore us;
        CLFViewBlock ub; ub.m_kind = CLFViewBlockKind::User; ub.m_status = CLFViewBlockStatus::Ok;
        ub.m_blockId = "user:td"; ub.m_turnId = "td";
        ub.m_lines.push_back(CLFViewLine{"abcdefghijklmnopqrstuvwxyz", CLFViewTone::Normal});
        us.apply(CLFViewEvent{1, 1, CLF::CLFView::CLFViewEventKind::BlockClosed, ub});
        const auto uv = CLFViewRenderer::render(us, detailed);
        expect(uv.size() >= 2_ul);
        expect(uv[0].m_text.rfind("❯ ", 0) == 0);
        expect(uv[1].m_text.rfind("  ", 0) == 0);
        for (const auto& line : uv) expect(CLFViewText::displayWidth(line.m_text) <= 20);

        // 工具 copyText：紧凑不出现；详细以缩进 Muted 行显示
        CLFViewStore ts;
        CLFViewBlock tb;
        tb.m_kind = CLFViewBlockKind::ToolInvocation;
        tb.m_status = CLFViewBlockStatus::Ok;
        tb.m_blockId = "tool:ct"; tb.m_turnId = "tt"; tb.m_callId = "ct";
        tb.m_title = "✓ tool x";
        tb.m_copyText = "raw copy line";
        tb.m_lines.push_back(CLFViewLine{"summary line", CLFViewTone::Normal});
        ts.apply(CLFViewEvent{1, 1, CLF::CLFView::CLFViewEventKind::BlockClosed, tb});
        const auto tc = CLFViewRenderer::render(ts, CLFViewRenderOptions{80, false, false});
        expect(joinLines(tc).find("raw copy line") == std::string::npos);
        const auto td = CLFViewRenderer::render(ts, CLFViewRenderOptions{80, true, false});
        expect(joinLines(td).find("  raw copy line") != std::string::npos);
        bool muted = false;
        for (const auto& line : td) if (line.m_text == "  raw copy line" && line.m_tone == CLFViewTone::Muted) muted = true;
        expect(muted);
    };

    "ui.verbose：工具 copyText仅verbose/detailed实时内联不丢尾；助手正文始终自动换行完整；同开不重复"_test = [] {
        CLFViewBlock assistant;
        assistant.m_blockId = "assistant:t"; assistant.m_turnId = "t";
        assistant.m_kind = CLFViewBlockKind::Assistant;
        assistant.m_status = CLFViewBlockStatus::Ok;
        const std::string longText = std::string(120, 'A') + "ASSTAIL";
        assistant.m_lines.push_back(CLFViewLine{longText, CLFViewTone::Normal});

        CLFViewBlock tool;
        tool.m_blockId = "tool:c"; tool.m_turnId = "t"; tool.m_callId = "c";
        tool.m_kind = CLFViewBlockKind::ToolInvocation;
        tool.m_status = CLFViewBlockStatus::Ok;
        tool.m_title = "✓ tool x";
        tool.m_lines.push_back(CLFViewLine{"summary line", CLFViewTone::Normal});
        tool.m_copyText = std::string("RAWCOPY") + std::string(100, 'B') + "VVTAIL";
        const std::vector<CLFViewBlock> blocks{assistant, tool};

        auto compact = CLFViewRenderer::render(blocks, CLFViewRenderOptions{40, false, false, false});
        const std::string cj = joinLines(compact);
        expect(cj.find("ASSTAIL") != std::string::npos);   // 助手主体默认也完整换行，不再截尾
        expect(cj.find("RAWCOPY") == std::string::npos);   // 默认不展开工具 copyText

        CLFViewRenderOptions verboseOpt; verboseOpt.m_width = 40; verboseOpt.m_verbose = true;
        auto verbose = CLFViewRenderer::render(blocks, verboseOpt);
        const std::string vj = joinLines(verbose);
        expect(vj.find("RAWCOPY") != std::string::npos);   // verbose 内联工具明细
        expect(vj.find("VVTAIL") != std::string::npos);    // 硬换行不丢尾
        expect(vj.find("ASSTAIL") != std::string::npos);   // 助手正文换行无损；verbose不再使文本更少
        int rawCount = 0;
        for (const auto& line : verbose) {
            if (line.m_text.find("RAWCOPY") != std::string::npos
                && line.m_tone == CLFViewTone::Muted) ++rawCount;
        }
        expect(rawCount == 1);
        // verbose 的工具明细续行也遵守宽度
        for (const auto& line : verbose) expect(CLFViewText::displayWidth(line.m_text) <= 40);

        CLFViewRenderOptions both = verboseOpt; both.m_detailed = true;
        auto bothLines = CLFViewRenderer::render(blocks, both);
        int bothCount = 0;
        for (const auto& line : bothLines) {
            if (line.m_text.find("RAWCOPY") != std::string::npos) ++bothCount;
        }
        expect(bothCount == 1);                            // detailed+verbose 不重复展开
        expect(joinLines(bothLines).find("ASSTAIL") != std::string::npos);   // detailed 全局换行
    };

    "详情截断标记：detailed/verbose 显示 Muted「… 详情已截断（后端/显示上限）」，compact 不显示"_test = [] {
        CLFViewBlock tb;
        tb.m_blockId = "tool:cap"; tb.m_turnId = "tcap"; tb.m_callId = "cap";
        tb.m_kind = CLFViewBlockKind::ToolInvocation;
        tb.m_status = CLFViewBlockStatus::Ok;
        tb.m_title = "✓ tool cap";
        tb.m_copyText = "retained detail";
        tb.m_detailTruncated = true;
        tb.m_detailTruncateReason = "单块上限";
        const std::vector<CLFViewBlock> blocks{tb};
        const std::string marker = "… 详情已截断（后端/显示上限）";
        auto compact = CLFViewRenderer::render(blocks, CLFViewRenderOptions{80, false, false, false});
        expect(joinLines(compact).find(marker) == std::string::npos);
        CLFViewRenderOptions detailed; detailed.m_detailed = true;
        auto dv = CLFViewRenderer::render(blocks, detailed);
        const std::string dj = joinLines(dv);
        expect(dj.find("  retained detail") != std::string::npos);
        expect(dj.find("  " + marker) != std::string::npos);
        bool muted = false;
        for (const auto& l : dv) if (l.m_text == "  " + marker && l.m_tone == CLFViewTone::Muted) muted = true;
        expect(muted);
        CLFViewRenderOptions verbose; verbose.m_verbose = true;
        expect(joinLines(CLFViewRenderer::render(blocks, verbose)).find(marker) != std::string::npos);
    };

    "§13.6 typed SubagentNotice：标签/完成图标/耗时终态tokens/截断正文净化；Failed/Cancelled独立身份；ASCII fallback"_test = [] {
        using CLF::CLFView::CLFSubagentNoticeInput;
        using CLF::CLFView::makeSubagentNoticeBlock;
        CLFSubagentNoticeInput ok;
        ok.m_taskId = "sub-abc"; ok.m_name = "progcheck"; ok.m_terminalCode = 1;
        ok.m_status = CLFViewBlockStatus::Ok;
        ok.m_text = "第一行\n第二行\x1B[31m\n";
        ok.m_durationMs = 20123; ok.m_tokens = 8175;
        CLFViewBlock b = makeSubagentNoticeBlock(ok);
        expect(b.m_noticeId == std::string("sub-abc:1"));
        expect(b.m_kind == CLFViewBlockKind::SubagentNotice);
        expect(b.m_status == CLFViewBlockStatus::Ok);
        expect(b.m_title == std::string("✓ 子任务结果 · progcheck · 完成 · 20s · 8175 tok"));
        expect(b.m_lines.size() == 2_ul);
        expect(b.m_lines[0].m_text == std::string("第一行"));
        expect(b.m_lines[1].m_text == std::string("第二行\\x1B[31m"));
        expect(b.m_lines[1].m_text.find('\x1B') == std::string::npos);
        const std::vector<CLFViewBlock> v{b};
        auto rich = CLFViewRenderer::render(v, CLFViewRenderOptions{80, false, false, false});
        expect(rich[0].m_tone == CLFViewTone::Success);
        expect(rich[0].m_text.rfind("✓ 子任务结果", 0) == 0);
        int bodyLines = 0;
        for (const auto& l : rich) if (l.m_text == "  第一行" || l.m_text == "  第二行\\x1B[31m") ++bodyLines;
        expect(bodyLines == 2);
        // Round49 color-on 真机见正文被前一行 Success 绿继承→正文显式 Muted：纯文本仍同字，语义tone灰。
        expect(b.m_lines[0].m_tone == CLFViewTone::Muted && b.m_lines[1].m_tone == CLFViewTone::Muted);
        for (const auto& l : rich) {
            if (l.m_text == "  第一行" || l.m_text.rfind("  第二行", 0) == 0)
                expect(l.m_tone == CLFViewTone::Muted);
        }
        auto ascii = CLFViewRenderer::render(v, CLFViewRenderOptions{80, false, true, false});
        expect(ascii[0].m_text.rfind("[OK] 子任务结果", 0) == 0);

        CLFSubagentNoticeInput failed = ok;
        failed.m_terminalCode = 2; failed.m_status = CLFViewBlockStatus::Failed;
        failed.m_name = "badjob"; failed.m_text.clear(); failed.m_diagnostic = "boom";
        failed.m_durationMs = 5070; failed.m_tokens = 0;
        auto fb = makeSubagentNoticeBlock(failed);
        expect(fb.m_noticeId == std::string("sub-abc:2"));
        expect(fb.m_noticeId != b.m_noticeId);   // 同 task 不同终态身份不同
        expect(fb.m_title == std::string("✗ 子任务结果 · badjob · 失败 · 5s"));   // 失败不显示tokens
        expect(fb.m_lines.size() == 1_ul && fb.m_lines[0].m_text == std::string("boom"));
        auto fr = CLFViewRenderer::render({fb}, CLFViewRenderOptions{80, false, false, false});
        expect(fr[0].m_tone == CLFViewTone::Error);
        expect(CLFViewRenderer::render({fb}, CLFViewRenderOptions{80, false, true, false})[0].m_text.rfind("[FAIL] 子任务结果", 0) == 0);

        CLFSubagentNoticeInput cancelled = ok;
        cancelled.m_terminalCode = 3; cancelled.m_status = CLFViewBlockStatus::Cancelled;
        cancelled.m_text.clear(); cancelled.m_diagnostic = "已取消(kill)"; cancelled.m_durationMs = 3200;
        auto cb = makeSubagentNoticeBlock(cancelled);
        expect(cb.m_noticeId == std::string("sub-abc:3"));
        expect(cb.m_title == std::string("⏹ 子任务结果 · progcheck · 已取消 · 3s"));
        expect(cb.m_lines.size() == 1_ul && cb.m_lines[0].m_text == std::string("已取消(kill)"));
        auto cr = CLFViewRenderer::render({cb}, CLFViewRenderOptions{80, false, false, false});
        expect(cr[0].m_tone == CLFViewTone::Warning);
        expect(CLFViewRenderer::render({cb}, CLFViewRenderOptions{80, false, true, false})[0].m_text.rfind("[STOP] 子任务结果", 0) == 0);
    };

    "detailed/verbose 去重：失败 execute_command 的 compact 诊断行若与 stderr 分区重复只显示一次，告警保留；compact 不变"_test = [] {
        CLFUiProjector p;
        CLFViewStore store;
        projectInto(store, p, toolStarted("t-fail", "c-fail", "execute_command", "runbad"));
        CLFAgentEvent ev;
        ev.m_type = CLFEventType::ToolFinished;
        ev.m_turnId = "t-fail"; ev.m_callId = "c-fail";
        ev.m_name = "execute_command"; ev.m_ok = false;
        ev.m_summary = R"({"success":false,"stderr":"RAWJSON-MUST-NOT-SHOW"})";
        CLFToolOutcomeMeta meta;
        meta.m_outcome = CLFToolOutcome::Failure;
        meta.m_failureKind = CLF::CLFTypes::CLFToolFailureKind::ProcessExit;
        meta.m_processExitCode = 2;
        meta.m_stdout = "out-line\n"; meta.m_stdoutLineCount = 1;
        meta.m_stderr = "bad\x1B[31m\nsecond\nthird\nfourth\n";
        meta.m_stderrLineCount = 4;
        CLF::CLFTypes::CLFToolWarning warn;
        warn.m_code = "test_warning"; warn.m_text = "WARN keep";
        meta.m_warnings.push_back(warn);
        ev.m_toolOutcome = meta;
        projectInto(store, p, ev);
        expect(store.blockCount() == 1_ul);
        if (store.blockCount() != 1_ul) return;
        const auto& b = store.blocks()[0];
        expect(b.m_lines.size() == 4_ul);   // 1 warning + 3 stderr 诊断行
        expect(b.m_copyText == std::string("stdout (1 行):\nout-line\nstderr (4 行):\nbad\\x1B[31m\nsecond\nthird\nfourth"));

        auto countText = [](const std::vector<CLFViewRenderedLine>& ls, const std::string& target) {
            int n = 0;
            for (const auto& l : ls) if (l.m_text == target) ++n;
            return n;
        };
        auto compact = CLFViewRenderer::render(store, CLFViewRenderOptions{80, false, false, false});
        expect(countText(compact, "  WARN keep") == 1);
        expect(countText(compact, "  bad\\x1B[31m") == 1);
        expect(joinLines(compact).find("fourth") == std::string::npos);   // compact 只前3诊断
        expect(joinLines(compact).find("stdout (1 行):") == std::string::npos);

        for (int mode = 0; mode < 2; ++mode) {
            CLFViewRenderOptions o; o.m_width = 80;
            if (mode == 0) o.m_detailed = true; else o.m_verbose = true;
            auto rendered = CLFViewRenderer::render(store, o);
            expect(countText(rendered, "  WARN keep") == 1);                  // 不同告警不误删
            expect(countText(rendered, "  bad\\x1B[31m") == 1);               // 摘要/详情只留一份
            expect(countText(rendered, "  second") == 1);
            expect(countText(rendered, "  third") == 1);
            expect(countText(rendered, "  fourth") == 1);                     // 仅详情中的完整第4行
            expect(countText(rendered, "  stdout (1 行):") == 1);
            expect(countText(rendered, "  out-line") == 1);
            // stdout raw 自带尾换行不再制造 stdout/stderr 段之间的空行。
            expect(joinLines(rendered).find("  out-line\n  stderr (4 行):") != std::string::npos);
            bool warningStillWarn = false;
            for (const auto& l : rendered)
                if (l.m_text == "  WARN keep" && l.m_tone == CLFViewTone::Warning) warningStillWarn = true;
            expect(warningStillWarn);
            expect(joinLines(rendered).find("RAWJSON") == std::string::npos);
        }
    };

    "写操作小diff高信号默认可见：compact显示全部已含改动的Added/Removed/context tone并省重复灰摘要；detailed/verbose保留摘要"_test = [] {
        CLFUiProjector p;
        CLFViewStore store;
        projectInto(store, p, toolStarted("t-diff", "c-diff", "write_file", "src/a.cpp"));
        CLFAgentEvent ev;
        ev.m_type = CLFEventType::ToolFinished;
        ev.m_turnId = "t-diff"; ev.m_callId = "c-diff";
        ev.m_name = "write_file"; ev.m_ok = true;
        ev.m_summary = R"({"success":true,"huge":"RAWJSON-NOT-DETAIL"})";
        CLFToolOutcomeMeta meta;
        meta.m_outcome = CLFToolOutcome::Success;
        meta.m_diffAdded = 1; meta.m_diffRemoved = 1; meta.m_diffHunks = 1;
        meta.m_diffLines = {std::string("  ⎿ +1 -1 in 1 hunk"), std::string("+added line"),
                            std::string("-removed line"), std::string(" context line")};
        meta.m_diffLineStyles = {3, 1, 2, 3};
        ev.m_toolOutcome = meta;
        projectInto(store, p, ev);
        expect(store.blockCount() == 1_ul);
        if (store.blockCount() != 1_ul) return;
        expect(store.blocks()[0].m_detailLines.size() == 4_ul);
        auto toneOf = [](const std::vector<CLFViewRenderedLine>& ls, const std::string& needle,
                         CLFViewTone& outTone) {
            for (const auto& l : ls) {
                if (l.m_text.find(needle) != std::string::npos) { outTone = l.m_tone; return true; }
            }
            return false;
        };
        expect(store.blocks()[0].m_compactDetailVisible);   // 1+1≤24且全部改动在预览中
        auto compact = CLFViewRenderer::render(store, CLFViewRenderOptions{80, false, false, false});
        CLFViewTone compactTone = CLFViewTone::Normal;
        expect(toneOf(compact, "+added line", compactTone)); expect(compactTone == CLFViewTone::Added);
        expect(toneOf(compact, "-removed line", compactTone)); expect(compactTone == CLFViewTone::Removed);
        expect(toneOf(compact, "context line", compactTone)); expect(compactTone == CLFViewTone::Muted);
        expect(joinLines(compact).find("in 1 hunk") == std::string::npos);   // 标题已有统计，不重复灰摘要
        expect(joinLines(compact).find("RAWJSON") == std::string::npos);
        for (int mode = 0; mode < 2; ++mode) {
            CLFViewRenderOptions o; o.m_width = 80;
            if (mode == 0) o.m_detailed = true; else o.m_verbose = true;
            auto rendered = CLFViewRenderer::render(store, o);
            CLFViewTone tone = CLFViewTone::Normal;
            expect(toneOf(rendered, "+added line", tone)); expect(tone == CLFViewTone::Added);
            expect(toneOf(rendered, "-removed line", tone)); expect(tone == CLFViewTone::Removed);
            expect(toneOf(rendered, "context line", tone)); expect(tone == CLFViewTone::Muted);
            expect(toneOf(rendered, "+1 -1 in 1 hunk", tone)); expect(tone == CLFViewTone::Muted);
            expect(joinLines(rendered).find("RAWJSON") == std::string::npos);
        }
    };

    "主显示区降噪：todo_write/compress_context成功簿记compact隐藏、Ctrl+O详细/verbose保留；失败仍必须显示"_test = [] {
        CLFViewStore store;
        CLFUiProjector p;
        using CLF::CLFTypes::CLFToolOutcome;
        // 运行中也不占主显示区；详细/调试可实时看到。
        projectInto(store, p, toolStarted("tq", "c-todo", "todo_write", R"({"todos":["SECRET_RAW"]})"));
        expect(store.blocks().size() == 1_ul && store.blocks()[0].m_compactHidden);
        CLFViewRenderOptions compact; compact.m_width = 80;
        expect(CLFViewRenderer::render(store, compact).empty());
        CLFViewRenderOptions detailed; detailed.m_width = 80; detailed.m_detailed = true;
        expect(joinLines(CLFViewRenderer::render(store, detailed)).find("todo_write") != std::string::npos);
        CLFViewRenderOptions verbose; verbose.m_width = 80; verbose.m_verbose = true;
        expect(joinLines(CLFViewRenderer::render(store, verbose)).find("todo_write") != std::string::npos);

        // 成功终态仍安静；块和详情保留供Ctrl+O审计。
        projectInto(store, p, toolFinished("tq", "c-todo", "todo_write", CLFToolOutcome::Success));
        expect(store.blocks()[0].m_status == CLFViewBlockStatus::Ok && store.blocks()[0].m_compactHidden);
        expect(CLFViewRenderer::render(store, compact).empty());
        const std::string audit = joinLines(CLFViewRenderer::render(store, detailed));
        expect(audit.find("✓ todo_write") != std::string::npos);
        expect(audit.find("SECRET_RAW") != std::string::npos);   // 旧事件回退摘要仅详细/verbose，不混compact

        // 同类失败例外：首行/诊断永不隐藏。
        projectInto(store, p, toolStarted("tq", "c-compress", "compress_context", "keep"));
        expect(CLFViewRenderer::render(store, compact).empty());
        projectInto(store, p, toolFinished("tq", "c-compress", "compress_context", CLFToolOutcome::Failure, "boom-diagnostic"));
        const std::string failLines = joinLines(CLFViewRenderer::render(store, compact));
        expect(failLines.find("✗ compress_context") != std::string::npos);
        expect(failLines.find("boom-diagnostic") != std::string::npos);
        expect(!store.blocks()[1].m_compactHidden);

        // 普通工具成功永不被隐藏（只限两个低信号内部簿记名）。
        projectInto(store, p, toolStarted("tq", "c-read", "read_file", "note.txt"));
        projectInto(store, p, toolFinished("tq", "c-read", "read_file", CLFToolOutcome::Success));
        expect(joinLines(CLFViewRenderer::render(store, compact)).find("read_file") != std::string::npos);
        expect(store.blocks()[2].m_compactHidden == false);
    };

    "todo_write成功详情人话清单：默认仍隐藏；Ctrl+O显示状态/内容语义tone，不露raw JSON；净化控制/换行，超50条有界提示"_test = [] {
        using CLF::CLFTypes::CLFToolOutcomeMeta;
        auto project = [](const CLFToolOutcomeMeta& meta, const std::string& rawSummary) {
            CLFViewStore s; CLFUiProjector p;
            projectInto(s, p, toolStarted("tt", "ct", "todo_write", "{}"));
            CLFAgentEvent ev;
            ev.m_type = CLFEventType::ToolFinished;
            ev.m_turnId = "tt"; ev.m_callId = "ct"; ev.m_name = "todo_write"; ev.m_ok = true;
            ev.m_summary = rawSummary; ev.m_toolOutcome = meta;
            projectInto(s, p, ev);
            return s;
        };
        CLFViewRenderOptions compact; compact.m_width = 100;
        CLFViewRenderOptions detailed; detailed.m_width = 100; detailed.m_detailed = true;
        CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
        m.m_todoKnown = true; m.m_todoTotalCount = 3;
        m.m_todoItems = {{"检查主显示区降噪", "in_progress"}, {"含\x1B[31m控制\n第二行", "pending"}, {"核对精细视图", "completed"}};
        auto s = project(m, R"({"success":true,"todos":[{"secret-todo-raw":"MUST_NOT_SHOW"}]})");
        expect(s.blockCount() == 1_ul);
        if (s.blockCount() == 1_ul) {
            expect(s.blocks()[0].m_compactHidden);
            expect(CLFViewRenderer::render(s, compact).empty());
            auto lines = CLFViewRenderer::render(s, detailed);
            const std::string txt = joinLines(lines);
            expect(txt.find("[OK] todo_write") != std::string::npos
                   || txt.find("✓ todo_write") != std::string::npos);
            expect(txt.find("进行中 · 检查主显示区降噪") != std::string::npos);
            expect(txt.find("待办 · 含") != std::string::npos);
            expect(txt.find("\\x1B[31m") != std::string::npos);   // ESC已是可见文本，不解释
            expect(txt.find('\x1B') == std::string::npos);
            expect(txt.find("第二行") != std::string::npos);       // 仍同一数据行内，不伪造第二行
            expect(txt.find("已完成 · 核对精细视图") != std::string::npos);
            expect(txt.find("MUST_NOT_SHOW") == std::string::npos);
            expect(txt.find("\"todos\"") == std::string::npos);
            CLFViewTone tone = CLFViewTone::Normal;
            for (const auto& l : lines) {
                if (l.m_text.find("进行中 ·") != std::string::npos) tone = l.m_tone;
            }
            expect(tone == CLFViewTone::Warning);
            for (const auto& l : lines) {
                if (l.m_text.find("已完成 ·") != std::string::npos) tone = l.m_tone;
            }
            expect(tone == CLFViewTone::Success);
            for (const auto& l : lines) {
                if (l.m_text.find("含\\x1B") != std::string::npos) tone = l.m_tone;
            }
            expect(tone == CLFViewTone::Muted);
            expect(s.blocks()[0].m_copyText.find("进行中 · 检查主显示区降噪") != std::string::npos);
        }
        CLFToolOutcomeMeta empty; empty.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
        empty.m_todoKnown = true; empty.m_todoTotalCount = 0;
        auto se = project(empty, R"({"success":true,"todos":[]})");
        expect(joinLines(CLFViewRenderer::render(se, detailed)).find("（空清单）") != std::string::npos);
        CLFToolOutcomeMeta many = empty; many.m_todoTotalCount = 52;
        many.m_todoItems.assign(50, CLF::CLFTypes::CLFTodoFactItem{"条目", "pending"});
        auto sm = project(many, R"({"success":true,"todos":[{"secret":"MUST_NOT_SHOW"}]})");
        const std::string mt = joinLines(CLFViewRenderer::render(sm, detailed));
        expect(mt.find("… 另有 2 项未显示（详情仅保留前 50 项）") != std::string::npos);
        expect(mt.find("MUST_NOT_SHOW") == std::string::npos);
    };

    "小diff默认例外边界：>24改动/预览遗漏任一改动/截断/样式未对齐→不开启compact详情，只留摘要；Ctrl+O仍按原文着色审计"_test = [] {
        using CLF::CLFTypes::CLFToolOutcomeMeta;
        auto projectedBlock = [](const CLFToolOutcomeMeta& meta, CLFViewStore& store) {
            CLFUiProjector p;
            projectInto(store, p, toolStarted("t-diff-limit", "c-diff-limit", "write_file", "a.txt"));
            CLFAgentEvent ev;
            ev.m_type = CLFEventType::ToolFinished;
            ev.m_turnId = "t-diff-limit"; ev.m_callId = "c-diff-limit";
            ev.m_name = "write_file"; ev.m_ok = true; ev.m_toolOutcome = meta;
            projectInto(store, p, ev);
            expect(store.blockCount() == 1_ul);
            return store.blockCount() == 1_ul ? store.blocks()[0] : CLFViewBlock{};
        };
        CLFViewRenderOptions compact; compact.m_width = 120;
        CLFViewRenderOptions detailed; detailed.m_width = 120; detailed.m_detailed = true;
        {
            CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_diffAdded = 25; m.m_diffRemoved = 0; m.m_diffHunks = 1;
            for (int i = 0; i < 25; ++i) { m.m_diffLines.push_back("+added-" + std::to_string(i)); m.m_diffLineStyles.push_back(1); }
            CLFViewStore s; const auto b = projectedBlock(m, s);
            expect(!b.m_compactDetailVisible);   // 无 m_diffFullLines：旧生产者回退，默认不铺开
            const std::string c = joinLines(CLFViewRenderer::render(s, compact));
            expect(c.find("+added-0") == std::string::npos);
            expect(c.find("+25 -0") != std::string::npos);   // 高信号统计仍在标题
            expect(joinLines(CLFViewRenderer::render(s, detailed)).find("+added-24") != std::string::npos);
        }
        {
            CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_diffAdded = 5; m.m_diffRemoved = 0; m.m_diffHunks = 2;
            m.m_diffLines = {"+only-first", " context"}; m.m_diffLineStyles = {1, 3};
            CLFViewStore s; const auto b = projectedBlock(m, s);
            expect(!b.m_compactDetailVisible);   // 后端说5新增但预览只含1：不冒充完整小diff
            expect(joinLines(CLFViewRenderer::render(s, compact)).find("+only-first") == std::string::npos);
        }
        {
            CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_diffAdded = 1; m.m_diffRemoved = 1; m.m_diffTruncated = true;
            m.m_diffLines = {"+p", "-q"}; m.m_diffLineStyles = {1, 2};
            CLFViewStore s; const auto b = projectedBlock(m, s);
            expect(!b.m_compactDetailVisible);
            expect(joinLines(CLFViewRenderer::render(s, compact)).find("+p") == std::string::npos);
            expect(joinLines(CLFViewRenderer::render(s, detailed)).find("+p") != std::string::npos);
        }
        {
            CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_diffAdded = 1; m.m_diffRemoved = 0;
            m.m_diffLines = {"+style-missing"};   // 对齐样式缺失→不能认证全部改动，仅摘要
            CLFViewStore s; const auto b = projectedBlock(m, s);
            expect(!b.m_compactDetailVisible);
            expect(joinLines(CLFViewRenderer::render(s, compact)).find("+style-missing") == std::string::npos);
        }
    };

    "大diff紧凑折叠：完整未裁剪预览C>24→前12改动+折叠F=C−18+末6；保留行号文本/tone，Ctrl+O仍全量"_test = [] {
        using CLF::CLFTypes::CLFToolOutcomeMeta;
        auto project = [](const CLFToolOutcomeMeta& meta) {
            CLFViewStore store;
            CLFUiProjector p;
            projectInto(store, p, toolStarted("t-fold", "c-fold", "write_file", "big.txt"));
            CLFAgentEvent ev;
            ev.m_type = CLFEventType::ToolFinished;
            ev.m_turnId = "t-fold"; ev.m_callId = "c-fold"; ev.m_name = "write_file";
            ev.m_ok = true; ev.m_toolOutcome = meta;
            projectInto(store, p, ev);
            expect(store.blockCount() == 1_ul);
            return store;
        };
        auto makeMeta = [](int total, bool missingOneFullLine) {
            CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_diffAdded = (total + 1) / 2;
            m.m_diffRemoved = total / 2;
            m.m_diffHunks = 2;
            for (int i = 0; i < total; ++i) {
                const bool added = (i % 2 == 0);
                const std::string line = "  " + std::to_string(i + 1)
                    + (added ? " + row-" : " - row-") + (i < 10 ? "0" : "") + std::to_string(i);
                m.m_diffFullLines.push_back(line);
                m.m_diffFullLineStyles.push_back(added ? 1 : 2);
            }
            if (missingOneFullLine) {   // 后端完整预览少一行→不能认证完整，不折叠
                m.m_diffFullLines.pop_back();
                m.m_diffFullLineStyles.pop_back();
            }
            // C>24 时模拟旧32行显示裁剪预览只含前8条：旧小diff认证不可能通过；
            // 只有新的 m_diffFullLines 完整事实才可认证折叠。C≤24 保留旧预览
            // 可认证的小diff路径以钉住边界不折叠。
            const int previewCount = total <= 24 ? total : 8;
            for (int i = 0; i < previewCount && i < static_cast<int>(m.m_diffFullLines.size()); ++i) {
                m.m_diffLines.push_back(m.m_diffFullLines[static_cast<std::size_t>(i)]);
                m.m_diffLineStyles.push_back(m.m_diffFullLineStyles[static_cast<std::size_t>(i)]);
            }
            return m;
        };
        auto toneOf = [](const std::vector<CLFViewRenderedLine>& lines, const std::string& needle,
                         CLFViewTone& outTone) {
            for (const auto& l : lines) {
                if (l.m_text.find(needle) != std::string::npos) { outTone = l.m_tone; return true; }
            }
            return false;
        };

        CLFViewStore store = project(makeMeta(25, false));
        const CLFViewBlock& b = store.blocks()[0];
        expect(b.m_compactDiffFolded);
        expect(!b.m_compactDetailVisible);
        expect(b.m_detailLines.size() == 25_ul);
        expect(b.m_copyText.find("row-24") != std::string::npos);

        CLFViewRenderOptions compact; compact.m_width = 120;
        const auto cLines = CLFViewRenderer::render(store, compact);
        const std::string c = joinLines(cLines);
        for (int i = 0; i <= 11; ++i) expect(c.find("row-" + std::string(i < 10 ? "0" : "") + std::to_string(i)) != std::string::npos);
        for (int i = 12; i <= 18; ++i) expect(c.find("row-" + std::to_string(i)) == std::string::npos);
        for (int i = 19; i <= 24; ++i) expect(c.find("row-" + std::to_string(i)) != std::string::npos);
        expect(c.find("… 折叠 7 行改动 · Ctrl+O 查看详情") != std::string::npos);
        expect(c.find("row-11") < c.find("… 折叠 7 行改动"));
        expect(c.find("… 折叠 7 行改动") < c.find("row-19"));
        int changedRows = 0;
        for (const auto& l : cLines) if (l.m_text.find(" row-") != std::string::npos) ++changedRows;
        expect(changedRows == 18);
        CLFViewTone t = CLFViewTone::Normal;
        expect(toneOf(cLines, "row-00", t) && t == CLFViewTone::Added);
        expect(toneOf(cLines, "row-01", t) && t == CLFViewTone::Removed);
        expect(toneOf(cLines, "row-19", t) && t == CLFViewTone::Removed);
        expect(toneOf(cLines, "… 折叠 7 行改动", t) && t == CLFViewTone::Muted);

        CLFViewRenderOptions detailed; detailed.m_width = 120; detailed.m_detailed = true;
        const std::string d = joinLines(CLFViewRenderer::render(store, detailed));
        for (int i = 0; i < 25; ++i) expect(d.find("row-" + std::string(i < 10 ? "0" : "") + std::to_string(i)) != std::string::npos);
        expect(d.find("折叠") == std::string::npos);
        CLFViewRenderOptions verbose; verbose.m_width = 120; verbose.m_verbose = true;
        const std::string vt = joinLines(CLFViewRenderer::render(store, verbose));
        expect(vt.find("row-24") != std::string::npos);
        expect(vt.find("折叠") == std::string::npos);

        // C=24 边界仍走旧「小diff全显」路径，不产生折叠提示。
        CLFViewStore boundary = project(makeMeta(24, false));
        expect(!boundary.blocks()[0].m_compactDiffFolded);
        expect(boundary.blocks()[0].m_compactDetailVisible);
        const std::string bc = joinLines(CLFViewRenderer::render(boundary, compact));
        expect(bc.find("row-23") != std::string::npos);
        expect(bc.find("折叠") == std::string::npos);

        // 完整预览缺一行：不认证、不折叠，仍只标题摘要；不显示被裁剪的改动。
        CLFViewStore broken = project(makeMeta(25, true));
        expect(!broken.blocks()[0].m_compactDiffFolded);
        expect(!broken.blocks()[0].m_compactDetailVisible);
        expect(joinLines(CLFViewRenderer::render(broken, compact)).find(" row-") == std::string::npos);

        // 后端截断同样不折叠，即便给了 full 预览。
        CLFToolOutcomeMeta tr = makeMeta(25, false);
        tr.m_diffTruncated = true;
        CLFViewStore trunc = project(tr);
        expect(!trunc.blocks()[0].m_compactDiffFolded);
        const std::string tc = joinLines(CLFViewRenderer::render(trunc, compact));
        expect(tc.find(" row-") == std::string::npos);
        expect(tc.find("已截断") != std::string::npos);   // 无精确计数但仍明示截断
        // 截断时 Ctrl+O 仍用后端未裁剪 retained 详情（不再只32行裁剪 preview）。
        expect(trunc.blocks()[0].m_detailLines.size() == 25_ul);
        expect(trunc.blocks()[0].m_detailTruncated);
        const std::string td = joinLines(CLFViewRenderer::render(trunc, detailed));
        expect(td.find("row-24") != std::string::npos);
        expect(td.find("row-00") != std::string::npos);
        expect(td.find("折叠") == std::string::npos);
        expect(td.find("详情已截断") != std::string::npos);
        const std::string tv = joinLines(CLFViewRenderer::render(trunc, verbose));
        expect(tv.find("row-24") != std::string::npos);
        expect(tv.find("折叠") == std::string::npos);
    };

    "execute_command紧凑耗时：后端实际ms→<1s毫秒/<60s一位小数秒/分钟秒；耗时在退出后行数前，未知-1/fallback不造"_test = [] {
        using CLF::CLFTypes::CLFToolOutcomeMeta;
        auto renderCompleted = [](const std::string& preview, const CLFToolOutcomeMeta& meta) -> std::string {
            CLFViewStore s; CLFUiProjector p;
            projectInto(s, p, toolStarted("tm", "cm", "execute_command", preview));
            CLFAgentEvent ev;
            ev.m_type = CLFEventType::ToolFinished;
            ev.m_turnId = "tm"; ev.m_callId = "cm"; ev.m_name = "execute_command";
            ev.m_ok = meta.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success;
            ev.m_toolOutcome = meta;
            projectInto(s, p, ev);
            return joinLines(CLFViewRenderer::render(s, CLFViewRenderOptions{120, false, false, false}));
        };
        CLFToolOutcomeMeta ok; ok.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
        ok.m_processExitCode = 0; ok.m_durationMs = 42; ok.m_stdoutLineCount = 1;
        std::string out = renderCompleted("echo hello", ok);
        expect(out.find("✓ execute_command echo hello · 退出 0 · 42ms · 1 行") != std::string::npos);
        ok.m_durationMs = 12345; ok.m_stdoutLineCount = 0;
        out = renderCompleted("echo none", ok);
        expect(out.find("✓ execute_command echo none · 退出 0 · 12.3s · 无输出") != std::string::npos);
        ok.m_durationMs = 65000; ok.m_stdoutLineCount = -1; ok.m_processExitCode.reset();
        out = renderCompleted("slow", ok);
        expect(out.find("✓ execute_command slow · 1m5s") != std::string::npos);
        ok.m_durationMs = -1;
        out = renderCompleted("unknown-time", ok);
        expect(out.find("✓ execute_command unknown-time") != std::string::npos);
        expect(out.find("ms") == std::string::npos);   // -1未知不造耗时/单位
        CLFToolOutcomeMeta fail; fail.m_outcome = CLF::CLFTypes::CLFToolOutcome::Failure;
        fail.m_failureKind = CLF::CLFTypes::CLFToolFailureKind::ProcessExit;
        fail.m_processExitCode = 2; fail.m_durationMs = 1500; fail.m_stdoutLineCount = 0;
        out = renderCompleted("false", fail);
        expect(out.find("✗ execute_command false · 退出 2 · 1.50s") != std::string::npos
               || out.find("✗ execute_command false · 退出 2 · 1.5s") != std::string::npos);
    };

    "Ctrl+O search/list详情用后端明文content：按真实换行显示命中/目录，不再铺转义raw JSON；默认compact仍只摘要"_test = [] {
        using CLF::CLFTypes::CLFToolOutcomeMeta;
        CLFViewRenderOptions compact; compact.m_width = 120;
        CLFViewRenderOptions detailed; detailed.m_width = 120; detailed.m_detailed = true;
        {
            CLFViewStore s; CLFUiProjector p;
            projectInto(s, p, toolStarted("tsr", "csr", "search_content", "needle"));
            CLFAgentEvent ev;
            ev.m_type = CLFEventType::ToolFinished; ev.m_turnId = "tsr"; ev.m_callId = "csr";
            ev.m_name = "search_content"; ev.m_ok = true;
            ev.m_summary = R"({"success":true,"content":"RAWJSON_MUST_NOT_SHOW\\nSECOND_ESCAPED","matchedLineCount":3})";
            CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_searchMatchedLineCount = 2; m.m_searchMatchedFileCount = 1; m.m_searchCountsComplete = true;
            m.m_searchContentKnown = true;
            m.m_searchContent = "a.cpp:1: needle one\nb.cpp:2: needle \x1B[31mred";
            ev.m_toolOutcome = m;
            projectInto(s, p, ev);
            expect(s.blockCount() == 1_ul);
            if (s.blockCount() == 1_ul) {
                const std::string c = joinLines(CLFViewRenderer::render(s, compact));
                expect(c.find("needle one") == std::string::npos);
                expect(c.find("RAWJSON_MUST_NOT_SHOW") == std::string::npos);
                expect(c.find("✓ search_content needle · 2 处命中 · 1 个文件") != std::string::npos);
                const auto dl = CLFViewRenderer::render(s, detailed);
                const std::string d = joinLines(dl);
                expect(d.find("a.cpp:1: needle one") != std::string::npos);
                expect(d.find("b.cpp:2: needle \\x1B[31mred") != std::string::npos);
                expect(d.find("RAWJSON_MUST_NOT_SHOW") == std::string::npos);
                expect(d.find("SECOND_ESCAPED") == std::string::npos);
                expect(d.find("\\n") == std::string::npos);   // 已还原真实换行，不是JSON转义串
                expect(d.find('\x1B') == std::string::npos);
                for (const auto& l : dl)
                    if (l.m_text.find("needle one") != std::string::npos) expect(l.m_tone == CLFViewTone::Muted);
            }
        }
        {
            CLFViewStore s; CLFUiProjector p;
            projectInto(s, p, toolStarted("tls", "cls", "list_directory", "src"));
            CLFAgentEvent ev;
            ev.m_type = CLFEventType::ToolFinished; ev.m_turnId = "tls"; ev.m_callId = "cls";
            ev.m_name = "list_directory"; ev.m_ok = true;
            ev.m_summary = R"({"success":true,"content":"RAW_LIST_JSON_MUST_NOT_SHOW\\n","todos":[]})";
            CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_listEntryCount = 2; m.m_listCountsComplete = true; m.m_listContentKnown = true;
            m.m_listContent = "[DIR]  sub\n[FILE] 中文名.cpp\n";
            ev.m_toolOutcome = m;
            projectInto(s, p, ev);
            expect(s.blockCount() == 1_ul);
            if (s.blockCount() == 1_ul) {
                const std::string c = joinLines(CLFViewRenderer::render(s, compact));
                expect(c.find("[FILE] 中文名.cpp") == std::string::npos);
                expect(c.find("RAW_LIST_JSON_MUST_NOT_SHOW") == std::string::npos);
                expect(c.find("✓ list_directory src · 2 项") != std::string::npos);
                const std::string d = joinLines(CLFViewRenderer::render(s, detailed));
                expect(d.find("[DIR]  sub") != std::string::npos);
                expect(d.find("[FILE] 中文名.cpp") != std::string::npos);
                expect(d.find("RAW_LIST_JSON_MUST_NOT_SHOW") == std::string::npos);
                expect(d.find("\\n") == std::string::npos);
            }
        }
    };

    "execute_command安全输入按需丰富：默认compact不显示完整命令；Ctrl+O/verbose显示Muted“输入:”及对齐多行，控制符净化不执行"_test = [] {
        CLFViewStore s; CLFUiProjector p;
        CLFAgentEvent st = toolStarted("ti", "ci", "execute_command", "powershell -File script.ps1");
        CLF::CLFTypes::CLFToolInvocationMeta inv;
        inv.m_safeName = "execute_command";
        inv.m_safeTarget = "powershell -File script.ps1";
        inv.m_detailAllowed = true;
        inv.m_safeInput = "powershell -NoProfile -File script.ps1\nWrite-Output \x1B[31mTAIL_INPUT";
        st.m_toolInvocation = inv;
        projectInto(s, p, st);
        CLFAgentEvent fin = st;
        fin.m_type = CLFEventType::ToolFinished; fin.m_ok = true;
        CLF::CLFTypes::CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
        m.m_processExitCode = 0; m.m_stdoutLineCount = 0;
        fin.m_toolOutcome = m;
        projectInto(s, p, fin);
        expect(s.blockCount() == 1_ul);
        if (s.blockCount() == 1_ul) {
            const auto& b = s.blocks()[0];
            expect(b.m_inputText.find("TAIL_INPUT") != std::string::npos);
            CLFViewRenderOptions compact; compact.m_width = 120;
            std::string txt = joinLines(CLFViewRenderer::render(s, compact));
            expect(txt.find("输入:") == std::string::npos);
            expect(txt.find("TAIL_INPUT") == std::string::npos);
            for (int mode = 0; mode < 2; ++mode) {
                CLFViewRenderOptions o; o.m_width = 120;
                if (mode == 0) o.m_detailed = true; else o.m_verbose = true;
                auto lines = CLFViewRenderer::render(s, o);
                txt = joinLines(lines);
                expect(txt.find("输入: powershell -NoProfile -File script.ps1") != std::string::npos);
                expect(txt.find("\\x1B[31mTAIL_INPUT") != std::string::npos);
                expect(txt.find('\x1B') == std::string::npos);
                bool inputMuted = false;
                for (const auto& l : lines)
                    if (l.m_text.find("TAIL_INPUT") != std::string::npos && l.m_tone == CLFViewTone::Muted) inputMuted = true;
                expect(inputMuted);
            }
        }
    };

    "助手Markdown显示降噪：去ATX标题#、成对**、内联反引号外壳；代码文字/围栏代码/未闭合/下划线原样；copyText保留原文"_test = [] {
        CLFViewBlock b;
        b.m_blockId = "assistant:md"; b.m_turnId = "md";
        b.m_kind = CLFViewBlockKind::Assistant; b.m_status = CLFViewBlockStatus::Ok;
        const std::string raw =
            "## 结论\n"
            "这是 **重点** 与 `code **保留**` 文本\n"
            "```cpp\n"
            "int **pp = nullptr;\n"
            "```\n"
            "### 小节 ###\n"
            "普通 **未闭合\n"
            "prefix __bold__ 不改";
        b.m_copyText = raw;
        for (const std::string& line : {"## 结论", "这是 **重点** 与 `code **保留**` 文本", "```cpp",
                                        "int **pp = nullptr;", "```", "### 小节 ###", "普通 **未闭合",
                                        "prefix __bold__ 不改"})
            b.m_lines.push_back(CLFViewLine{line, CLFViewTone::Normal});
        for (bool detailed : {false, true}) {
            CLFViewRenderOptions o; o.m_width = 120; o.m_detailed = detailed;
            auto lines = CLFViewRenderer::render(std::vector<CLFViewBlock>{b}, o);
            const std::string txt = joinLines(lines);
            expect(txt.find("## 结论") == std::string::npos);
            expect(txt.find("结论") != std::string::npos);
            expect(txt.find("**重点**") == std::string::npos);
            expect(txt.find("这是 重点 与 code **保留** 文本") != std::string::npos);
            expect(txt.find("`code") == std::string::npos);   // 内联反引号外壳去掉，代码文字与内部星号保留
            expect(txt.find("int **pp = nullptr;") != std::string::npos);
            expect(txt.find("### 小节 ###") == std::string::npos);
            expect(txt.find("小节") != std::string::npos);
            expect(txt.find("普通 **未闭合") != std::string::npos);
            expect(txt.find("prefix __bold__ 不改") != std::string::npos);
            expect(txt.find("```cpp") != std::string::npos);   // fence行保留，只作状态边界
        }
        expect(b.m_copyText == raw);   // 不修改块/复制原文；仅渲染显示简化
        // 无m_lines的旧/流式fallback同样轻量降噪。
        CLFViewBlock fb = b; fb.m_lines.clear();
        const std::string ftxt = joinLines(CLFViewRenderer::render(std::vector<CLFViewBlock>{fb}, CLFViewRenderOptions{120,false,false,false}));
        expect(ftxt.find("**重点**") == std::string::npos);
        expect(ftxt.find("这是 重点 与 code **保留** 文本") != std::string::npos);
        expect(ftxt.find("int **pp = nullptr;") != std::string::npos);
    };

    "助手Markdown管道表轻量可读化：去外框/分隔行、列以│对齐布局；表头Muted；代码围栏内表原样；原文保留"_test = [] {
        CLFViewBlock b;
        b.m_blockId = "assistant:tbl"; b.m_turnId = "tbl";
        b.m_kind = CLFViewBlockKind::Assistant; b.m_status = CLFViewBlockStatus::Ok;
        const std::vector<std::string> rawLines = {
            "| 项 | 内容 |", "|---|---|", "| 定位 | `CLFServer` 引擎 |", "| 分支 | master |",
            "tail **ok**", "```text", "| code | untouched |", "|---|---|", "```"};
        for (const auto& l : rawLines) {
            b.m_lines.push_back(CLFViewLine{l, CLFViewTone::Normal});
            if (!b.m_copyText.empty()) b.m_copyText += '\n';
            b.m_copyText += l;
        }
        for (bool detailed : {false, true}) {
            CLFViewRenderOptions o; o.m_width = 120; o.m_detailed = detailed;
            auto lines = CLFViewRenderer::render(std::vector<CLFViewBlock>{b}, o);
            const std::string txt = joinLines(lines);
            expect(txt.find("项  │  内容") != std::string::npos);
            expect(txt.find("定位  │  CLFServer 引擎") != std::string::npos);
            expect(txt.find("分支  │  master") != std::string::npos);
            expect(txt.find("tail ok") != std::string::npos);
            expect(txt.find("| 项 | 内容 |") == std::string::npos);   // 非代码表去掉原外框
            size_t sepCount = 0, pos = 0;
            const std::string sep = "|---|---|";
            while ((pos = txt.find(sep, pos)) != std::string::npos) { ++sepCount; pos += sep.size(); }
            expect(sepCount == 1_ul);   // 唯一保留的是围栏代码内的原样表，不处理
            expect(txt.find("| code | untouched |") != std::string::npos);
            bool headerMuted = false;
            for (const auto& l : lines)
                if (l.m_text.find("项  │  内容") != std::string::npos && l.m_tone == CLFViewTone::Muted)
                    headerMuted = true;
            expect(headerMuted);
        }
        expect(b.m_copyText == std::string("| 项 | 内容 |\n|---|---|\n| 定位 | `CLFServer` 引擎 |\n| 分支 | master |\ntail **ok**\n```text\n| code | untouched |\n|---|---|\n```"));
    };

    "用户修订三层工具卡：明亮主命令→绿色结果行→Muted浅色摘要仅前4行，余6行折叠提示仅compact；Ctrl+O完整展开不重复"_test = [] {
        using CLF::CLFTypes::CLFToolOutcomeMeta;
        CLFViewStore s; CLFUiProjector p;
        projectInto(s, p, toolStarted("t3l", "c3l", "execute_command", "echo loop"));
        CLFAgentEvent ev;
        ev.m_type = CLFEventType::ToolFinished; ev.m_turnId = "t3l"; ev.m_callId = "c3l";
        ev.m_name = "execute_command"; ev.m_ok = true;
        CLFToolOutcomeMeta m; m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
        m.m_processExitCode = 0; m.m_durationMs = -1; m.m_stdoutLineCount = 10;
        m.m_stderrLineCount = 0;   // 两分区行数已知才走完整命令详情事实
        for (int i = 1; i <= 10; ++i) m.m_stdout += "out-" + std::to_string(i) + "\n";
        ev.m_toolOutcome = m;
        projectInto(s, p, ev);
        expect(s.blockCount() == 1_ul);
        if (s.blockCount() != 1_ul) return;
        expect(s.blocks()[0].m_lines.size() == 4_ul && s.blocks()[0].m_summaryHiddenLines == 6);
        auto compact = CLFViewRenderer::render(s, CLFViewRenderOptions{120, false, false, false});
        const std::string cj = joinLines(compact);
        auto findTone = [&](const std::vector<CLFViewRenderedLine>& ls, const std::string& needle) {
            for (const auto& l : ls) if (l.m_text.find(needle) != std::string::npos) return l.m_tone;
            return CLFViewTone::Normal;
        };
        expect(findTone(compact, "⚙ execute_command echo loop") == CLFViewTone::Normal);
        expect(findTone(compact, "✓ execute_command echo loop · 退出 0 · 10 行") == CLFViewTone::Success);
        expect(findTone(compact, "  out-1") == CLFViewTone::Muted);
        expect(findTone(compact, "  out-4") == CLFViewTone::Muted);
        expect(cj.find("out-5") == std::string::npos);       // 默认摘要预算外（用户：4行）
        expect(findTone(compact, "… +6 行 · Ctrl+O 展开") == CLFViewTone::Muted);
        // detailed/verbose：主命令/绿色结果仍各一份；完整stdout全部可见且不重复前4行或折叠提示。
        for (int mode = 0; mode < 2; ++mode) {
            CLFViewRenderOptions o; o.m_width = 120;
            if (mode == 0) o.m_detailed = true; else o.m_verbose = true;
            auto full = CLFViewRenderer::render(s, o);
            const std::string fj = joinLines(full);
            int actionCount = 0, titleCount = 0, out1Count = 0;
            for (const auto& l : full) {
                if (l.m_text.find("⚙ execute_command echo loop") != std::string::npos) ++actionCount;
                if (l.m_text.find("✓ execute_command echo loop") != std::string::npos) ++titleCount;
                if (l.m_text.find("out-1") != std::string::npos
                    && l.m_text.find("out-10") == std::string::npos) ++out1Count;
            }
            expect(actionCount == 1 && titleCount == 1 && out1Count == 1);
            expect(fj.find("out-4") != std::string::npos && fj.find("out-5") != std::string::npos
                   && fj.find("out-9") != std::string::npos && fj.find("out-10") != std::string::npos);
            expect(fj.find("Ctrl+O 展开") == std::string::npos);   // 已完整显示，无假折叠提示
        }
    };

    "用户回退diff样式：恢复后端原行号预览`2 + BETA`/`2 - beta`与上下文数字，红绿tone保留；compact仍不重复灰摘要"_test = [] {
        CLFViewBlock b;
        b.m_blockId = "tool:cdiff"; b.m_turnId = "tdiff"; b.m_callId = "cdiff";
        b.m_kind = CLFViewBlockKind::ToolInvocation;
        b.m_status = CLFViewBlockStatus::Ok;
        b.m_actionText = "⚙ edit_file src/a.cpp";
        b.m_title = "✓ edit_file src/a.cpp · +1 -1 · 1 hunk";
        b.m_compactDetailVisible = true;
        b.m_detailLines = {
            {"  ⎿ +1 -1 in 1 hunk", CLFViewTone::Muted},
            {"  @@ -1 +1 @@", CLFViewTone::Muted},
            {"    1   alpha", CLFViewTone::Muted},
            {"    2 + BETA", CLFViewTone::Added},
            {"    2 - beta", CLFViewTone::Removed}};
        for (const auto& l : b.m_detailLines) {
            if (!b.m_copyText.empty()) b.m_copyText += '\n';
            b.m_copyText += l.m_text;
        }
        for (int mode = 0; mode < 2; ++mode) {
            CLFViewRenderOptions o; o.m_width = 120;
            if (mode == 0) o.m_detailed = true; else o.m_verbose = true;
            auto lines = CLFViewRenderer::render(std::vector<CLFViewBlock>{b}, o);
            const std::string txt = joinLines(lines);
            // 用户明确要求：按原先显示行数，行号不要去掉；恢复后端原预览。
            expect(txt.find("    2 + BETA") != std::string::npos);
            expect(txt.find("    2 - beta") != std::string::npos);
            expect(txt.find("    1   alpha") != std::string::npos);
            expect(txt.find("@@ -1 +1 @@") != std::string::npos);
            CLFViewTone tone = CLFViewTone::Normal;
            for (const auto& l : lines) if (l.m_text.find("+ BETA") != std::string::npos) tone = l.m_tone;
            expect(tone == CLFViewTone::Added);
            for (const auto& l : lines) if (l.m_text.find("- beta") != std::string::npos) tone = l.m_tone;
            expect(tone == CLFViewTone::Removed);
        }
        auto compact = CLFViewRenderer::render(std::vector<CLFViewBlock>{b}, CLFViewRenderOptions{120, false, false, false});
        const std::string c = joinLines(compact);
        expect(c.find("⚙ edit_file src/a.cpp") != std::string::npos);
        expect(c.find("✓ edit_file src/a.cpp · +1 -1 · 1 hunk") != std::string::npos);
        expect(c.find("    2 + BETA") != std::string::npos && c.find("    2 - beta") != std::string::npos);
        expect(c.find("    1   alpha") != std::string::npos);
        expect(c.find("+1 -1 in 1 hunk") == std::string::npos);   // 默认不与标题重复灰摘要
        // copyText仍原始带行号后端明文，不改原文/复制载荷。
        expect(b.m_copyText.find("    2 + BETA") != std::string::npos);
    };

    "思考行可见性策略：legacy保持；rich默认compact隐藏噪声，Ctrl+T显式或Ctrl+O详细/verbose展开"_test = [] {
        // legacy/non-rich：原行为，不因新策略消失。
        expect(shouldRenderThinkingRows(false, false, false));
        expect(shouldRenderThinkingRows(false, true, false));
        expect(!shouldExpandThinkingLines(false, false));
        expect(shouldExpandThinkingLines(true, false));
        // rich compact：默认完全安静；用户显式Ctrl+T立即可见并展开。
        expect(!shouldRenderThinkingRows(true, false, false));
        expect(shouldRenderThinkingRows(true, true, false));
        expect(shouldExpandThinkingLines(true, false));
        // rich审计层：Ctrl+O detailed或ui.verbose=true自动展开完整推理行。
        expect(shouldRenderThinkingRows(true, false, true));
        expect(shouldExpandThinkingLines(false, true));
        expect(shouldExpandThinkingLines(true, true));
    };
};

int main() {}
