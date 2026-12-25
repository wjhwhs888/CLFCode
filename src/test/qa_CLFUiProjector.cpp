// qa_CLFUiProjector.cpp — UI V1-B 投影第一阶段：领域事件→CLFViewEvent（含接 Store）
// 覆盖对话生命周期（User/Assistant 流式/final/中断/失败）与工具卡过渡投影、
// 块身份/终态/净化接缝。正式 UI-VIEW/ID 全量 oracle（outcome/facts/diff/通知）
// 待后端元数据与后续批次，不在此宣称整体 PASS。

#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFTUI/CLFViewStore.hpp"
#include "CLFTypes/CLFEvents.hpp"
#include "CLFView/CLFUiProjector.hpp"
#include "CLFView/CLFViewToolOutcome.hpp"

using namespace boost::ut;
using CLF::CLFTUI::CLFViewStore;
using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventType;
using namespace CLF::CLFView;

namespace {

CLFAgentEvent turnStarted(const std::string& turnId, const std::string& text) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::TurnStarted;
    ev.m_turnId = turnId;
    ev.m_text = text;
    return ev;
}

CLFAgentEvent contentDelta(const std::string& turnId, const std::string& text) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::ContentDelta;
    ev.m_turnId = turnId;
    ev.m_text = text;
    return ev;
}

CLFAgentEvent turnFinished(const std::string& turnId, const std::string& text) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::TurnFinished;
    ev.m_turnId = turnId;
    ev.m_text = text;
    return ev;
}

CLFAgentEvent interrupted(const std::string& turnId, bool inputCommitted = true) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::Interrupted;
    ev.m_turnId = turnId;
    ev.m_inputCommitted = inputCommitted;
    return ev;
}

CLFAgentEvent turnFailed(const std::string& turnId, const std::string& errorText) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::TurnFailed;
    ev.m_turnId = turnId;
    ev.m_errorText = errorText;
    return ev;
}

CLFAgentEvent toolStarted(const std::string& turnId, const std::string& callId,
                          const std::string& name, const std::string& preview) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::ToolStarted;
    ev.m_turnId = turnId;
    ev.m_callId = callId;
    ev.m_name = name;
    ev.m_argsPreview = preview;
    return ev;
}

CLFAgentEvent toolFinished(const std::string& turnId, const std::string& callId,
                           const std::string& name, bool ok) {
    CLFAgentEvent ev;
    ev.m_type = CLFEventType::ToolFinished;
    ev.m_turnId = turnId;
    ev.m_callId = callId;
    ev.m_name = name;
    ev.m_ok = ok;
    return ev;
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

void feed(CLFViewStore& store, const std::vector<CLFViewEvent>& events) {
    for (const auto& e : events) expect(store.apply(e));
}

} // anonymous namespace

const boost::ut::suite<"CLFUiProjector"> tests = [] {
    "TurnStarted → 一个 User 终态块：净化+分行+身份 user:<turnId>"_test = [] {
        CLFUiProjector p;
        CLFViewStore s;
        auto out = p.project(turnStarted("turn-1", "a\r\nb\tc"));
        expect(out.size() == 1_ul);
        expect(out[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(out[0].m_revision == 1_u64);
        expect(out[0].m_protocolVersion == kClfViewProtocolVersion);
        const CLFViewBlock& b = out[0].m_block;
        expect(b.m_blockId == std::string("user:turn-1"));
        expect(b.m_turnId == std::string("turn-1"));
        expect(b.m_kind == CLFViewBlockKind::User);
        expect(b.m_status == CLFViewBlockStatus::Ok);
        expect(b.m_copyText == std::string("a\nb   c"));
        expect(b.m_lines.size() == 2_ul);
        expect(b.m_lines.size() == 2_ul && b.m_lines[0].m_text == std::string("a"));
        expect(b.m_lines.size() == 2_ul && b.m_lines[1].m_text == std::string("b   c"));
        expect(!b.m_trusted);
        expect(b.m_sanitizeAsData);
        expect(p.revision() == 1_u64);
        expect(p.currentTurnId() == std::string("turn-1"));

        feed(s, out);
        expect(s.blockCount() == 1_ul);
        expect(s.blocks()[0].m_kind == CLFViewBlockKind::User);
        expect(s.revision() == 1_u64);

        // 空文本 TurnStarted 仍切换当前回合，但不造空 User 块
        auto empty = p.project(turnStarted("turn-2", ""));
        expect(empty.empty());
        expect(p.currentTurnId() == std::string("turn-2"));
        expect(p.revision() == 1_u64);
    };

    "ContentDelta 多次 → 同一 assistant 流式块累积；Store 合成预览"_test = [] {
        CLFUiProjector p;
        CLFViewStore s;
        auto u = p.project(turnStarted("turn-1", "请回答"));
        auto d1 = p.project(contentDelta("turn-1", "你"));
        expect(d1.size() == 1_ul);
        expect(d1[0].m_kind == CLFViewEventKind::AssistantDelta);
        expect(d1[0].m_revision == 2_u64);
        expect(d1[0].m_text == std::string("你"));
        expect(d1[0].m_block.m_blockId == std::string("assistant:turn-1"));
        expect(d1[0].m_block.m_turnId == std::string("turn-1"));
        expect(d1[0].m_block.m_kind == CLFViewBlockKind::Assistant);
        expect(d1[0].m_block.m_status == CLFViewBlockStatus::Streaming);

        auto d2 = p.project(contentDelta("turn-1", "好"));
        expect(d2.size() == 1_ul);
        expect(d2[0].m_revision == 3_u64);
        expect(p.revision() == 3_u64);

        feed(s, u);
        feed(s, d1);
        feed(s, d2);
        expect(s.blockCount() == 2_ul);   // user + assistant
        const CLFViewBlock* live = s.findBlock("turn-1", "assistant:turn-1");
        expect(live != nullptr);
        if (live) {
            expect(live->m_kind == CLFViewBlockKind::Assistant);
            expect(live->m_status == CLFViewBlockStatus::Streaming);
            expect(live->m_copyText == std::string("你好"));
            expect(live->m_lines.size() == 1_ul && live->m_lines[0].m_text == std::string("你好"));
        }
        expect(s.revision() == 3_u64);
    };

    "TurnFinished final 全文替换流式块（不重复）；重复/迟到事件忽略；空 final 不建块"_test = [] {
        CLFUiProjector p;
        CLFViewStore s;
        auto u = p.project(turnStarted("t-final", "q"));
        auto d = p.project(contentDelta("t-final", "草稿"));
        auto f = p.project(turnFinished("t-final", "最终全文\n第二行"));
        expect(f.size() == 1_ul);
        expect(f[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(f[0].m_revision == 3_u64);
        expect(f[0].m_block.m_blockId == std::string("assistant:t-final"));
        expect(f[0].m_block.m_turnId == std::string("t-final"));
        expect(f[0].m_block.m_kind == CLFViewBlockKind::Assistant);
        expect(f[0].m_block.m_status == CLFViewBlockStatus::Ok);
        expect(f[0].m_block.m_copyText == std::string("最终全文\n第二行"));
        expect(f[0].m_block.m_lines.size() == 2_ul);

        feed(s, u); feed(s, d); feed(s, f);
        expect(s.blockCount() == 2_ul);
        expect(s.revision() == 3_u64);
        const CLFViewBlock* fin = s.findBlock("t-final", "assistant:t-final");
        expect(fin != nullptr && fin->m_status == CLFViewBlockStatus::Ok);
        expect(fin != nullptr && fin->m_copyText == std::string("最终全文\n第二行"));
        expect(fin != nullptr && fin->m_lines.size() == 2_ul);

        // 终态后迟到 delta / 重复或冲突 final：projector 不再产出事件
        expect(p.project(contentDelta("t-final", "late")).empty());
        expect(p.project(turnFinished("t-final", "另一全文")).empty());
        expect(s.blockCount() == 2_ul);
        expect(s.revision() == 3_u64);
        expect(s.blocks()[1].m_copyText == std::string("最终全文\n第二行"));

        // 无 delta 直接 final（syncTurn 自 turnId 启动）→ 单个 assistant 终态块
        CLFUiProjector direct;
        auto only = direct.project(turnFinished("t-direct", "only final"));
        expect(only.size() == 1_ul);
        expect(only[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(only[0].m_block.m_status == CLFViewBlockStatus::Ok);
        expect(only[0].m_block.m_copyText == std::string("only final"));

        // 空 final + 无 delta：不造空 assistant 块并冻结迟到 delta
        CLFUiProjector empty;
        expect(empty.project(turnStarted("t-empty", "q")).size() == 1_ul);
        expect(empty.project(turnFinished("t-empty", "")).empty());
        expect(empty.project(contentDelta("t-empty", "late")).empty());
    };

    "Interrupted：未定稿 assistant 流式块收敛 Interrupted；后续 delta/final 忽略"_test = [] {
        CLFUiProjector p;
        CLFViewStore s;
        auto u = p.project(turnStarted("t-int", "q"));
        auto d = p.project(contentDelta("t-int", "部分"));
        auto i = p.project(interrupted("t-int", true));
        expect(i.size() == 1_ul);
        expect(i[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(i[0].m_revision == 3_u64);
        expect(i[0].m_block.m_blockId == std::string("assistant:t-int"));
        expect(i[0].m_block.m_status == CLFViewBlockStatus::Interrupted);
        expect(i[0].m_block.m_copyText == std::string("部分"));

        feed(s, u); feed(s, d); feed(s, i);
        const CLFViewBlock* b = s.findBlock("t-int", "assistant:t-int");
        expect(b != nullptr && b->m_status == CLFViewBlockStatus::Interrupted);
        expect(p.project(contentDelta("t-int", "late")).empty());
        expect(p.project(turnFinished("t-int", "late final")).empty());

        // 摘要期/预取消（inputCommitted=false 且无内容）不产生块
        CLFUiProjector pre;
        expect(pre.project(interrupted("t-pre", false)).empty());
        expect(pre.revision() == 0_u64);
    };

    "TurnFailed：部分 assistant 收敛 Failed + 单个 FinalError（净化）；重复失败忽略"_test = [] {
        CLFUiProjector p;
        CLFViewStore s;
        auto u = p.project(turnStarted("t-fail", "q"));
        auto d = p.project(contentDelta("t-fail", "部分"));
        auto f = p.project(turnFailed("t-fail", std::string("连接失败 \x1B[31mred")));
        expect(f.size() == 2_ul);
        expect(f[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(f[0].m_block.m_blockId == std::string("assistant:t-fail"));
        expect(f[0].m_block.m_status == CLFViewBlockStatus::Failed);
        expect(f[0].m_block.m_copyText == std::string("部分"));
        expect(f[1].m_kind == CLFViewEventKind::FinalError);
        expect(f[1].m_revision == 4_u64);
        expect(f[1].m_block.m_blockId == std::string("error:t-fail"));
        expect(f[1].m_block.m_turnId == std::string("t-fail"));
        expect(f[1].m_block.m_kind == CLFViewBlockKind::Error);
        expect(f[1].m_block.m_status == CLFViewBlockStatus::Failed);
        expect(f[1].m_block.m_copyText == std::string("连接失败 \\x1B[31mred"));
        expect(f[1].m_block.m_lines.size() == 1_ul);
        expect(f[1].m_block.m_lines.size() == 1_ul
               && f[1].m_block.m_lines[0].m_tone == CLFViewTone::Error);
        expect(contains(f[1].m_block.m_title, "连接失败"));
        expect(!contains(f[1].m_block.m_copyText, std::string("\x1B")));

        feed(s, u); feed(s, d); feed(s, f);
        expect(s.blockCount() == 3_ul);   // user + failed partial assistant + error
        expect(s.blocks()[1].m_status == CLFViewBlockStatus::Failed);
        expect(s.blocks()[2].m_kind == CLFViewBlockKind::Error);
        expect(s.blocks()[2].m_status == CLFViewBlockStatus::Failed);
        expect(s.blocks()[2].m_blockId == std::string("error:t-fail"));

        expect(p.project(turnFailed("t-fail", "again")).empty());
        expect(p.project(contentDelta("t-fail", "late")).empty());
        expect(s.blockCount() == 3_ul);

        // 无部分输出时 TurnFailed 只产生一个 FinalError
        CLFUiProjector onlyErr;
        auto e = onlyErr.project(turnFailed("t-only", "致命错误"));
        expect(e.size() == 1_ul);
        expect(e[0].m_kind == CLFViewEventKind::FinalError);
        expect(e[0].m_block.m_blockId == std::string("error:t-only"));
    };

    "ToolStarted/ToolFinished：同一 tool:<callId> 卡就地收敛；安全净化；缺身份忽略"_test = [] {
        CLFUiProjector p;
        CLFViewStore s;
        const auto started = toolStarted("t-tool", "c1", "read_file", "src/a.cpp");
        auto o = p.project(started);
        expect(o.size() == 1_ul);
        expect(o[0].m_kind == CLFViewEventKind::BlockOpened);
        expect(o[0].m_revision == 1_u64);
        expect(o[0].m_block.m_blockId == std::string("tool:c1"));
        expect(o[0].m_block.m_turnId == std::string("t-tool"));
        expect(o[0].m_block.m_callId == std::string("c1"));
        expect(o[0].m_block.m_kind == CLFViewBlockKind::ToolInvocation);
        expect(o[0].m_block.m_status == CLFViewBlockStatus::Running);
        expect(contains(o[0].m_block.m_title, "read_file"));
        expect(contains(o[0].m_block.m_title, "src/a.cpp"));

        auto finEv = toolFinished("t-tool", "c1", "read_file", true);
        auto f = p.project(finEv);
        expect(f.size() == 1_ul);
        expect(f[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(f[0].m_revision == 2_u64);
        expect(f[0].m_block.m_blockId == std::string("tool:c1"));
        expect(f[0].m_block.m_status == CLFViewBlockStatus::Ok);
        expect(contains(f[0].m_block.m_title, "read_file"));
        expect(contains(f[0].m_block.m_title, "src/a.cpp"));   // 复用 Started 的安全目标

        feed(s, o); feed(s, f);
        expect(s.blockCount() == 1_ul);
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.revision() == 2_u64);

        // 失败：legacy displayError fallback 经净化成 Error 数据行，状态 ✗
        CLFUiProjector pf;
        auto so = pf.project(toolStarted("t2", "c2", "execute_command", "echo hi"));
        CLFAgentEvent bad = toolFinished("t2", "c2", "execute_command", false);
        bad.m_displayError = std::string("boom \x1B[31mred");
        auto bo = pf.project(bad);
        expect(bo.size() == 1_ul);
        expect(bo[0].m_block.m_status == CLFViewBlockStatus::Failed);
        expect(contains(bo[0].m_block.m_title, "✗ "));
        expect(contains(bo[0].m_block.m_title, "execute_command"));
        expect(bo[0].m_block.m_lines.size() == 1_ul);
        expect(bo[0].m_block.m_lines.size() == 1_ul
               && bo[0].m_block.m_lines[0].m_text == std::string("boom \\x1B[31mred"));
        expect(bo[0].m_block.m_lines.size() == 1_ul
               && bo[0].m_block.m_lines[0].m_tone == CLFViewTone::Error);

        // 警告保留为 Warning 行（成功也可有）
        CLFUiProjector pw;
        pw.project(toolStarted("t3", "c3", "execute_command", "echo warn"));
        CLFAgentEvent warn = toolFinished("t3", "c3", "execute_command", true);
        warn.m_warningText = "⚠ 危险命令提醒";
        auto wo = pw.project(warn);
        expect(wo.size() == 1_ul);
        expect(wo[0].m_block.m_lines.size() == 1_ul);
        expect(wo[0].m_block.m_lines.size() == 1_ul
               && wo[0].m_block.m_lines[0].m_tone == CLFViewTone::Warning);
        expect(wo[0].m_block.m_status == CLFViewBlockStatus::Ok);

        // interrupted 错误类型 → Cancelled / ⏹
        CLFUiProjector pc;
        pc.project(toolStarted("t4", "c4", "read_file", "a"));
        CLFAgentEvent cancel = toolFinished("t4", "c4", "read_file", false);
        cancel.m_errorKind = "interrupted";
        auto co = pc.project(cancel);
        expect(co.size() == 1_ul);
        expect(co[0].m_block.m_status == CLFViewBlockStatus::Cancelled);
        expect(contains(co[0].m_block.m_title, "⏹ "));
    };

    "非投影事件/缺身份事件返回空且不推进 revision；reset 清回合/工具状态"_test = [] {
        CLFUiProjector p;
        CLFAgentEvent reasoning;
        reasoning.m_type = CLFEventType::ReasoningDelta;
        reasoning.m_turnId = "t1";
        reasoning.m_text = "think";
        expect(p.project(reasoning).empty());
        CLFAgentEvent status;
        status.m_type = CLFEventType::StatusChanged;
        expect(p.project(status).empty());
        CLFAgentEvent terr;
        terr.m_type = CLFEventType::TurnError;
        terr.m_turnId = "t1";
        terr.m_text = "⚠ retry";
        expect(p.project(terr).empty());
        expect(p.revision() == 0_u64);

        expect(p.project(contentDelta("", "x")).empty());
        expect(p.project(toolStarted("", "c1", "read_file", "a")).empty());
        expect(p.project(toolStarted("t1", "", "read_file", "a")).empty());
        expect(p.project(toolFinished("t1", "", "read_file", true)).empty());
        expect(p.revision() == 0_u64);

        expect(p.project(toolStarted("t1", "c1", "read_file", "zzz-target")).size() == 1_ul);
        expect(p.revision() == 1_u64);
        p.reset();
        expect(p.revision() == 0_u64);
        expect(p.currentTurnId().empty());
        auto after = p.project(toolFinished("t1", "c1", "read_file", true));
        expect(after.size() == 1_ul);
        expect(after[0].m_revision == 1_u64);
        expect(!contains(after[0].m_block.m_title, "zzz-target"));   // reset 清掉已存目标
    };

    "Typed outcome：六态→块状态/符号/ASCII 逐项；终态冻结（含新增两态）；typed 优先 legacy"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        struct Row {
            CLFToolOutcome outcome;
            CLFViewBlockStatus status;
            const char* glyph;
            const char* ascii;
        };
        const Row rows[] = {
            {CLFToolOutcome::Success, CLFViewBlockStatus::Ok, "✓", "[OK]"},
            {CLFToolOutcome::Failure, CLFViewBlockStatus::Failed, "✗", "[FAIL]"},
            {CLFToolOutcome::Cancelled, CLFViewBlockStatus::Cancelled, "⏹", "[STOP]"},
            {CLFToolOutcome::Uncertain, CLFViewBlockStatus::Uncertain, "?", "?"},
            {CLFToolOutcome::DispatchedUnverified, CLFViewBlockStatus::DispatchedUnverified,
             "↗", "[sent-unverified]"},
            {CLFToolOutcome::Partial, CLFViewBlockStatus::Partial, "◐", "[partial]"}
        };
        for (const Row& row : rows) {
            expect(viewStatusForToolOutcome(row.outcome) == row.status);
            expect(std::string(toolOutcomeGlyph(row.outcome)) == std::string(row.glyph));
            expect(std::string(toolOutcomeAsciiLabel(row.outcome)) == std::string(row.ascii));
            if (row.outcome != CLFToolOutcome::Success) {
                expect(std::string(toolOutcomeGlyph(row.outcome)) != std::string("✓"));
            }

            CLFUiProjector p;
            CLFViewStore s;
            auto opened = p.project(toolStarted("t", "c", "some_tool", "target"));
            CLFAgentEvent fin = toolFinished("t", "c", "some_tool", true);  // m_ok 被 typed 覆盖
            CLF::CLFTypes::CLFToolOutcomeMeta meta;
            meta.m_outcome = row.outcome;
            meta.m_failureKind = row.outcome == CLFToolOutcome::Failure
                ? CLF::CLFTypes::CLFToolFailureKind::ToolError
                : CLF::CLFTypes::CLFToolFailureKind::None;
            meta.m_durationMs = 42;
            fin.m_toolOutcome = meta;
            auto closed = p.project(fin);
            expect(closed.size() == 1_ul);
            expect(closed[0].m_kind == CLFViewEventKind::BlockClosed);
            expect(closed[0].m_block.m_status == row.status);
            expect(closed[0].m_block.m_blockId == std::string("tool:c"));
            expect(closed[0].m_block.m_title.rfind(std::string(row.glyph) + " ", 0) == 0);
            expect(contains(closed[0].m_block.m_title, "some_tool"));
            expect(contains(closed[0].m_block.m_title, "target"));

            feed(s, opened);
            for (const auto& e : closed) expect(s.apply(e));
            expect(s.blocks()[0].m_status == row.status);
            // 六态均为终态（含 DispatchedUnverified/Partial）：迟到 Running 更新不得复活
            CLFViewBlock late = s.blocks()[0];
            late.m_status = CLFViewBlockStatus::Running;
            late.m_title = "late";
            CLFViewEvent up;
            up.m_kind = CLFViewEventKind::BlockUpdated;
            up.m_block = late;
            expect(!s.apply(up));
            expect(s.blocks()[0].m_status == row.status);
            expect(s.blocks()[0].m_title != std::string("late"));
        }

        // typed reason/warnings 优先于 legacy 文本；无 typed outcome 才用 legacy fallback
        CLFUiProjector p;
        p.project(toolStarted("t2", "c2", "some_tool", "target"));
        CLFAgentEvent f = toolFinished("t2", "c2", "some_tool", false);
        f.m_displayError = "legacy error must not show";
        f.m_warningText = "legacy warning must not show";
        CLF::CLFTypes::CLFToolOutcomeMeta meta;
        meta.m_outcome = CLFToolOutcome::Failure;
        meta.m_failureKind = CLF::CLFTypes::CLFToolFailureKind::ToolError;
        meta.m_reason = "typed boom \x1B[31m";
        meta.m_warnings.push_back(CLF::CLFTypes::CLFToolWarning{"wcode", "typed warning", false});
        f.m_toolOutcome = meta;
        auto out = p.project(f);
        expect(out.size() == 1_ul);
        expect(out[0].m_block.m_status == CLFViewBlockStatus::Failed);
        std::string joined;
        bool sawTypedWarn = false, sawTypedReason = false;
        for (const auto& line : out[0].m_block.m_lines) {
            joined += line.m_text + "\n";
            if (line.m_text == std::string("typed warning")
                && line.m_tone == CLFViewTone::Warning) sawTypedWarn = true;
            if (line.m_text == std::string("typed boom \\x1B[31m")
                && line.m_tone == CLFViewTone::Error) sawTypedReason = true;
        }
        expect(sawTypedWarn);
        expect(sawTypedReason);
        expect(!contains(joined, "legacy error must not show"));
        expect(!contains(joined, "legacy warning must not show"));
        expect(!contains(joined, std::string("\x1B")));

        // CUA captured：Success/✓ 但明确“已捕获（不代表动作成功）”；不泄露不存在的 raw args
        CLFUiProjector pc;
        pc.project(toolStarted("tc", "cc", "computer_screenshot", "screenshot window=win-1"));
        CLFAgentEvent fc = toolFinished("tc", "cc", "computer_screenshot", true);
        CLF::CLFTypes::CLFToolOutcomeMeta cua;
        cua.m_outcome = CLFToolOutcome::Success;
        cua.m_cuaStatus = "captured";
        fc.m_toolOutcome = cua;
        auto cout = pc.project(fc);
        expect(cout.size() == 1_ul);
        expect(cout[0].m_block.m_status == CLFViewBlockStatus::Ok);
        expect(contains(cout[0].m_block.m_title, "✓ "));
        bool sawCapturedNote = false;
        for (const auto& line : cout[0].m_block.m_lines) {
            if (line.m_text == std::string("已捕获（不代表动作成功）")) sawCapturedNote = true;
        }
        expect(sawCapturedNote);
    };

    "TurnError：仅按后端 CLFNoticeClass——TransientStatus 只进单行槽不建块；FinalError 落一个错误块并去重 TurnFailed"_test = [] {
        using CLF::CLFTypes::CLFNoticeClass;
        CLFUiProjector p;
        CLFViewStore s;
        auto u = p.project(turnStarted("t1", "q"));
        CLFAgentEvent wait;   // 重试等待：TransientStatus
        wait.m_type = CLFEventType::TurnError;
        wait.m_turnId = "t1";
        wait.m_text = "\n⚠ 网络错误  — retry 1/3\n";
        wait.m_noticeClass = CLFNoticeClass::TransientStatus;
        auto tr = p.project(wait);
        expect(tr.size() == 1_ul);
        expect(tr[0].m_kind == CLFViewEventKind::TransientStatus);
        expect(tr[0].m_revision == 2_u64);
        expect(tr[0].m_text == std::string("⚠ 网络错误 — retry 1/3"));
        expect(tr[0].m_text.find('\n') == std::string::npos);
        expect(tr[0].m_block.m_blockId.empty());   // TransientStatus 无块载荷

        feed(s, u);          // Store content revision 1 / 1 block
        expect(!s.apply(tr[0]));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 1_u64);   // 瞬态不推进内容 revision
        expect(s.transientStatus() == std::string("⚠ 网络错误 — retry 1/3"));
        expect(s.transientTone() == CLFViewTone::Warning);

        // 重试成功后的最终回答：清槽，只留正常块
        auto fin = p.project(turnFinished("t1", "成功"));
        expect(fin.size() == 1_ul);
        expect(fin[0].m_block.m_status == CLFViewBlockStatus::Ok);
        feed(s, fin);
        expect(s.blockCount() == 2_ul);
        expect(s.revision() == 2_u64);
        expect(s.transientStatus().empty());
        expect(s.transientTone() == CLFViewTone::Normal);

        // FinalError TurnError（致命 HTTP/Stream error）→ error 块；随后 TurnFailed 不重复 error 块
        CLFUiProjector pf;
        CLFViewStore sf;
        auto uf = pf.project(turnStarted("t2", "q"));            // rev1 User
        auto df = pf.project(contentDelta("t2", "部分"));         // rev2 delta
        CLFAgentEvent fatalEv;
        fatalEv.m_type = CLFEventType::TurnError;
        fatalEv.m_turnId = "t2";
        fatalEv.m_text = std::string("HTTP 401 \x1B[31mUnauthorized");
        fatalEv.m_noticeClass = CLFNoticeClass::FinalError;
        auto er = pf.project(fatalEv);                            // rev3 error block
        expect(er.size() == 1_ul);
        expect(er[0].m_kind == CLFViewEventKind::FinalError);
        expect(er[0].m_revision == 3_u64);
        expect(er[0].m_block.m_blockId == std::string("error:t2"));
        expect(er[0].m_block.m_kind == CLFViewBlockKind::Error);
        expect(er[0].m_block.m_status == CLFViewBlockStatus::Failed);
        expect(er[0].m_block.m_copyText == std::string("HTTP 401 \\x1B[31mUnauthorized"));

        auto tf = pf.project(turnFailed("t2", "HTTP 401 Unauthorized"));
        expect(tf.size() == 1_ul);                                // 只收敛未定稿 assistant，不再发 error
        expect(tf[0].m_kind == CLFViewEventKind::BlockClosed);
        expect(tf[0].m_block.m_blockId == std::string("assistant:t2"));
        expect(tf[0].m_block.m_status == CLFViewBlockStatus::Failed);
        expect(tf[0].m_revision == 4_u64);

        feed(sf, uf); feed(sf, df); feed(sf, er); feed(sf, tf);
        expect(sf.blockCount() == 3_ul);   // user + failed partial assistant + 单个 error
        expect(sf.blocks()[2].m_blockId == std::string("error:t2"));
        expect(sf.revision() == 4_u64);
        expect(pf.project(turnFailed("t2", "again")).empty());

        // 无部分输出的致命 TurnError + TurnFailed：最终只有 Error 块，TurnFailed 不产出
        CLFUiProjector p2;
        expect(p2.project(turnStarted("t3", "q")).size() == 1_ul);
        CLFAgentEvent fatalEv2;
        fatalEv2.m_type = CLFEventType::TurnError;
        fatalEv2.m_turnId = "t3";
        fatalEv2.m_text = "Too many errors";
        fatalEv2.m_noticeClass = CLFNoticeClass::FinalError;
        expect(p2.project(fatalEv2).size() == 1_ul);
        expect(p2.revision() == 2_u64);
        expect(p2.project(turnFailed("t3", "Too many errors")).empty());
        expect(p2.revision() == 2_u64);

        // None / HistoryNotice 不投影（旧事件/历史不落瞬态/错误块）
        CLFUiProjector pn;
        CLFAgentEvent unclassified;
        unclassified.m_type = CLFEventType::TurnError;
        unclassified.m_turnId = "t9";
        unclassified.m_text = "⚠ retry";
        unclassified.m_noticeClass = CLFNoticeClass::None;
        expect(pn.project(unclassified).empty());
        unclassified.m_noticeClass = CLFNoticeClass::HistoryNotice;
        expect(pn.project(unclassified).empty());
        expect(pn.revision() == 0_u64);
    };

    "execute_command 正式摘要：退出码/白名单正常结果/行数/≤2 内联成功/≤3 失败诊断/无退出码不造 N"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        auto produce = [](CLFToolOutcome outcome, CLFToolFailureKind failureKind,
                          std::optional<int> exitCode,
                          const std::string& stdoutText, int stdoutLines,
                          const std::string& stderrText, int stderrLines) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-cmd", "c-cmd", "execute_command", "echo hi"));
            CLFAgentEvent ev = toolFinished("t-cmd", "c-cmd", "execute_command", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = outcome;
            m.m_failureKind = failureKind;
            m.m_processExitCode = exitCode;
            m.m_durationMs = 42;
            m.m_stdout = stdoutText;
            m.m_stdoutLineCount = stdoutLines;
            m.m_stderr = stderrText;
            m.m_stderrLineCount = stderrLines;
            if (outcome == CLFToolOutcome::Failure) m.m_reason = "raw result text must not duplicate";
            ev.m_toolOutcome = m;
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };

        // 成功 exit0，stdout 3 个非空行：用户修订后默认浅色摘要最多4行，
        // 3行全部显示；状态行仍显示退出码/行数。
        CLFViewBlock b = produce(CLFToolOutcome::Success, CLFToolFailureKind::None,
                                 std::optional<int>(0), "line1\nline2\nline3\n", 3, "", 0);
        expect(b.m_status == CLFViewBlockStatus::Ok);
        expect(contains(b.m_title, "✓ execute_command echo hi"));
        expect(contains(b.m_title, "退出 0"));
        expect(contains(b.m_title, "3 行"));
        expect(!contains(b.m_title, "无输出"));
        expect(b.m_lines.size() == 3_ul && b.m_summaryHiddenLines == 0);
        expect(b.m_actionText == std::string("⚙ execute_command echo hi"));

        // 9行输出：用户修订默认摘要只显示前4行，明确余5行由Ctrl+O展开（数据仍全保留）。
        b = produce(CLFToolOutcome::Success, CLFToolFailureKind::None,
                    std::optional<int>(0), "1\n2\n3\n4\n5\n6\n7\n8\n9\n", 9, "", 0);
        expect(b.m_lines.size() == 4_ul && b.m_lines[3].m_text == std::string("4"));
        expect(b.m_summaryHiddenLines == 5);
        expect(b.m_lines[0].m_tone == CLFViewTone::Muted);   // 浅色摘要
        expect(contains(b.m_copyText, "9\n"));

        // 成功短输出（CRLF/空行容错）：内联，Muted浅色摘要
        b = produce(CLFToolOutcome::Success, CLFToolFailureKind::None,
                    std::optional<int>(0), "a\r\n\r\nb\r\n", 2, "", 0);
        expect(b.m_lines.size() == 2_ul);
        expect(b.m_lines.size() == 2_ul && b.m_lines[0].m_text == std::string("a")
               && b.m_lines[1].m_text == std::string("b"));
        expect(b.m_lines.size() == 2_ul && b.m_lines[0].m_tone == CLFViewTone::Muted);
        expect(contains(b.m_title, "2 行"));

        // 成功空输出 → 无输出
        b = produce(CLFToolOutcome::Success, CLFToolFailureKind::None,
                    std::optional<int>(0), "", 0, "", 0);
        expect(contains(b.m_title, "无输出"));
        expect(b.m_lines.empty());

        // 白名单 exit1 Success：✓ + “退出 1（正常结果）”，绝不显示 ✗
        b = produce(CLFToolOutcome::Success, CLFToolFailureKind::None,
                    std::optional<int>(1), "no match", 1, "", 0);
        expect(b.m_status == CLFViewBlockStatus::Ok);
        expect(contains(b.m_title, "退出 1（正常结果）"));
        expect(!contains(b.m_title, "✗"));
        expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_text == std::string("no match"));
        expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_tone == CLFViewTone::Muted);

        // 失败 exit3：优先 stderr 非空前3行，超出只计折叠行数；不混 stdout；不重复 m_reason
        b = produce(CLFToolOutcome::Failure, CLFToolFailureKind::ProcessExit,
                    std::optional<int>(3), "stdout-should-not-appear", 1,
                    "err1\n\nboom\nextra\n", 3);
        expect(b.m_status == CLFViewBlockStatus::Failed);
        expect(contains(b.m_title, "✗ execute_command echo hi"));
        expect(contains(b.m_title, "退出 3"));
        expect(b.m_lines.size() == 3_ul);
        expect(b.m_lines.size() == 3_ul && b.m_lines[0].m_text == std::string("err1")
               && b.m_lines[1].m_text == std::string("boom")
               && b.m_lines[2].m_text == std::string("extra"));
        bool allError = true;
        for (const auto& line : b.m_lines) if (line.m_tone != CLFViewTone::Error) allError = false;
        expect(allError);
        std::string joined;
        for (const auto& line : b.m_lines) joined += line.m_text + "\n";
        expect(!contains(joined, "stdout-should-not-appear"));
        expect(!contains(joined, "raw result text must not duplicate"));

        // 失败且 stderr 无非空行 → 取 stdout 前 3 行
        b = produce(CLFToolOutcome::Failure, CLFToolFailureKind::ProcessExit,
                    std::optional<int>(2), "out1\r\nout2", 2, "\n", 0);
        expect(b.m_lines.size() == 2_ul);
        expect(b.m_lines.size() == 2_ul && b.m_lines[0].m_text == std::string("out1")
               && b.m_lines[1].m_text == std::string("out2"));
        expect(b.m_lines.size() == 2_ul && b.m_lines[0].m_tone == CLFViewTone::Error);
        expect(contains(b.m_title, "退出 2"));

        // 超时 Failure/Timeout：无退出码 → 标题不得出现“退出 N”；诊断可取 stderr
        b = produce(CLFToolOutcome::Failure, CLFToolFailureKind::Timeout,
                    std::nullopt, "", 0, "timed out\n", 1);
        expect(b.m_status == CLFViewBlockStatus::Failed);
        expect(!contains(b.m_title, "退出"));
        expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_text == std::string("timed out"));
        expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_tone == CLFViewTone::Error);

        // 取消：⏹、无退出码；不把 stdout/stderr 当失败诊断内联
        b = produce(CLFToolOutcome::Cancelled, CLFToolFailureKind::Cancelled,
                    std::nullopt, "partial output", 1, "stopped", 1);
        expect(b.m_status == CLFViewBlockStatus::Cancelled);
        expect(contains(b.m_title, "⏹ execute_command echo hi"));
        expect(!contains(b.m_title, "退出"));
        expect(b.m_lines.empty());

        // 内联 stdout 行同样净化原始控制字节
        b = produce(CLFToolOutcome::Success, CLFToolFailureKind::None,
                    std::optional<int>(0), std::string("\x1B[31mred\n"), 1, "", 0);
        expect(b.m_lines.size() == 1_ul);
        expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_text == std::string("\\x1B[31mred"));
        expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_text.find('\x1B') == std::string::npos);
    };

    "read_file 正式摘要：实际范围/返回行数/1024进制大小；缺失字段省略；不输出正文"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        auto produce = [](const std::string& target,
                          int start, int end, int returned, int total,
                          long long sizeBytes, bool truncated) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-read", "c-read", "read_file", target));
            CLFAgentEvent ev = toolFinished("t-read", "c-read", "read_file", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
            m.m_durationMs = 12;
            m.m_readStartLine = start;
            m.m_readEndLine = end;
            m.m_readReturnedLineCount = returned;
            m.m_readTotalLineCount = total;
            m.m_readSizeBytes = sizeBytes;
            m.m_readTruncated = truncated;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"content":"SECRET-BODY-MUST-NOT-IN-COMPACT"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };

        // 完整读取 20 行/1200B：路径范围、返回行数、1.2 KB；正文绝不进 compact lines
        CLFViewBlock b = produce("src/a.cpp", 1, 20, 20, 100, 1200, false);
        expect(b.m_status == CLFViewBlockStatus::Ok);
        expect(b.m_title == std::string("✓ read_file src/a.cpp:1-20 · 20 行 · 1.2 KB · 12ms"));
        expect(b.m_lines.empty());   // compact 不包含正文数据行

        // 局部实际范围（请求上限不冒充实测）：5-8 行，大小 <1024 → B
        b = produce("src/b.cpp", 5, 8, 4, -1, 512, true);
        expect(b.m_title == std::string("✓ read_file src/b.cpp:5-8 · 4 行 · 512 B · 已截断 · 12ms"));
        // 已知总数大于返回数：明确「共 N 行」+「已截断」，不冒充读完。
        b = produce("src/partial.cpp", 2, 5, 4, 5, 512, true);
        expect(b.m_title == std::string("✓ read_file src/partial.cpp:2-5 · 4 行 · 512 B · 共 5 行 · 已截断 · 12ms"));

        // 0 行返回：不显示 0-0 范围，但显示 0 行 + 真实大小
        b = produce("src/empty.cpp", 0, 0, 0, 0, 0, false);
        expect(b.m_title == std::string("✓ read_file src/empty.cpp · 0 行 · 0 B · 12ms"));

        // size 未知：省略大小；total 未知/已知不影响返回行数与范围
        b = produce("src/unknown.cpp", 1, 3, 3, -1, -1, false);
        expect(b.m_title == std::string("✓ read_file src/unknown.cpp:1-3 · 3 行 · 12ms"));

        // returnedLineCount 未知(-1)：不造行数/范围/大小，只保留基础安全标题
        b = produce("src/old.cpp", 0, 0, -1, -1, -1, false);
        expect(b.m_title == std::string("✓ read_file src/old.cpp · 12ms"));
        expect(b.m_lines.empty());

        // 1024 进制边界：1023 B → "1023 B"；1024 B → "1.0 KB"
        b = produce("src/b1.cpp", 1, 1, 1, 1, 1023, false);
        expect(b.m_title == std::string("✓ read_file src/b1.cpp:1-1 · 1 行 · 1023 B · 12ms"));
        b = produce("src/b2.cpp", 1, 1, 1, 1, 1024, false);
        expect(b.m_title == std::string("✓ read_file src/b2.cpp:1-1 · 1 行 · 1.0 KB · 12ms"));
    };

    "V1-C 详情分区第二阶段：read_file content 用已结构化正文替代 raw JSON；execute_command stdout/stderr 分区并净化控制符"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        {
            CLFUiProjector p;
            p.project(toolStarted("t-detail-r", "c-detail-r", "read_file", "a.txt"));
            CLFAgentEvent ev = toolFinished("t-detail-r", "c-detail-r", "read_file", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
            m.m_readReturnedLineCount = 3;
            m.m_readContentKnown = true;
            m.m_readContent = "第一行\nsecond\n\x1B[31mred\n";
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"content":"RAWJSON-MUST-NOT-SHOW"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            if (!out.empty()) {
                const auto& b = out[0].m_block;
                expect(contains(b.m_copyText, "content (3 行):"));
                expect(contains(b.m_copyText, "第一行\nsecond\n"));
                expect(contains(b.m_copyText, "\\x1B[31mred"));   // 正文控制字节仍净化
                expect(b.m_copyText.find('\x1B') == std::string::npos);
                expect(!contains(b.m_copyText, "RAWJSON"));
            }
        }
        {
            CLFUiProjector p;
            p.project(toolStarted("t-detail-c", "c-detail-c", "execute_command", "echo hi"));
            CLFAgentEvent ev = toolFinished("t-detail-c", "c-detail-c", "execute_command", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
            m.m_processExitCode = 0;
            m.m_stdout = "hi\nline2\n";
            m.m_stderr = "warn\x1B[31m\n";
            m.m_stdoutLineCount = 2;
            m.m_stderrLineCount = 1;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"stdout":"RAWJSON-MUST-NOT-SHOW"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            if (!out.empty()) {
                const auto& b = out[0].m_block;
                // 短 stdout 已由 compact 内联（block.lines），详情不再重复 stdout 文本。
                expect(b.m_lines.size() == 2_ul);
                expect(b.m_lines.size() == 2_ul && b.m_lines[0].m_text == std::string("hi")
                       && b.m_lines[1].m_text == std::string("line2"));
                expect(b.m_copyText == std::string("stderr (1 行):\nwarn\\x1B[31m"));
                expect(b.m_copyText.find('\x1B') == std::string::npos);
                expect(!contains(b.m_copyText, "RAWJSON"));
            }
        }
        {
            // 短 stdout 且 stderr 空：已内联 stdout 无需任何重复详情；不得回退 raw JSON。
            CLFUiProjector p;
            p.project(toolStarted("t-detail-s", "c-detail-s", "execute_command", "echo hello"));
            CLFAgentEvent ev = toolFinished("t-detail-s", "c-detail-s", "execute_command", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_processExitCode = 0;
            m.m_stdout = "hello\n";
            m.m_stdoutLineCount = 1;
            m.m_stderrLineCount = 0;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"stdout":"RAWJSON-MUST-NOT-SHOW","stderr":""})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            if (!out.empty()) {
                const auto& b = out[0].m_block;
                expect(b.m_copyText.empty());   // detailFromFacts 阻止 raw summary fallback
                expect(b.m_lines.size() == 1_ul && b.m_lines[0].m_text == std::string("hello"));
                expect(b.m_title == std::string("✓ execute_command echo hello · 退出 0 · 1 行"));
            }
        }
        {
            CLFUiProjector p;
            p.project(toolStarted("t-detail-e", "c-detail-e", "execute_command", "echo none"));
            CLFAgentEvent ev = toolFinished("t-detail-e", "c-detail-e", "execute_command", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_processExitCode = 0;
            m.m_stdoutLineCount = 0;
            m.m_stderrLineCount = 0;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"stdout":"","stderr":""})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            if (!out.empty()) {
                expect(out[0].m_block.m_copyText == std::string("stdout (0 行): (空)\nstderr (0 行): (空)"));
            }
        }
    };

    "web_fetch 详情分区：HTTP + 实际接收 body；二进制/已截断/空省略正文；敏感 headers 不进详情，无raw JSON"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        auto produce = [](int status, const std::string& body, bool binary, bool truncated) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-we", "c-we", "web_fetch", "https://example.com/"));
            CLFAgentEvent ev = toolFinished("t-we", "c-we", "web_fetch", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_webHttpStatus = status;
            m.m_webResponseKnown = true;
            m.m_webBody = body;
            m.m_webBodyBytes = static_cast<long long>(body.size());
            m.m_webBinary = binary;
            m.m_webTruncated = truncated;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"headers":"Set-Cookie: SECRET=1","body":"RAWJSON-SECRET"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };
        const std::string html = "<html>\n<body>\x1B[31m red\n</body>\n<html>\n";
        CLFViewBlock b = produce(200, html, false, false);
        expect(b.m_copyText == std::string("http 200\nbody (") + std::to_string(html.size())
               + " B):\n<html>\n<body>\\x1B[31m red\n</body>\n<html>");
        expect(b.m_copyText.find('\x1B') == std::string::npos);
        expect(!contains(b.m_copyText, "RAWJSON-SECRET"));
        expect(!contains(b.m_copyText, "Set-Cookie"));

        b = produce(206, "BINARYRAW", true, true);
        expect(b.m_copyText == std::string("http 206\nbody (9 B) (已截断): (二进制，省略)"));
        expect(!contains(b.m_copyText, "BINARYRAW"));
        expect(b.m_title == std::string("✓ web_fetch https://example.com/ · HTTP 206 · 9 B · 二进制 · 已截断"));

        b = produce(204, "", false, false);
        expect(b.m_copyText == std::string("http 204\nbody (0 B): (空)"));
        expect(b.m_title == std::string("✓ web_fetch https://example.com/ · HTTP 204 · 0 B"));
    };

    "write diff 事实第一阶段：完整成功→标题 +A -R · N hunk；copyText 用安全预览非原始JSON；截断不猜计数并标详情截断"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        auto produce = [](bool truncated) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-w", "c-w", "write_file", "src/a.cpp"));
            CLFAgentEvent ev = toolFinished("t-w", "c-w", "write_file", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
            m.m_durationMs = 8;
            m.m_operation = "update";
            m.m_path = "src/a.cpp";
            m.m_diffAdded = truncated ? 5 : 2;
            m.m_diffRemoved = truncated ? 3 : 1;
            m.m_diffHunks = truncated ? 2 : 1;
            m.m_diffTruncated = truncated;
            m.m_diffLines = {std::string("  ⎿  +2 -1 in 1 hunk"),
                             std::string("+新行\x1B[31m"),
                             std::string("-旧行"),
                             std::string(" context")};
            if (truncated) m.m_diffLines = {std::string("  ⎿  diff truncated"), std::string("+partial only")};
            m.m_diffLineStyles = truncated ? std::vector<int>{3, 1} : std::vector<int>{3, 1, 2, 3};
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"huge":"RAWJSON-MUST-NOT-BE-COMPACT-DETAIL"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };

        CLFViewBlock b = produce(false);
        expect(b.m_status == CLFViewBlockStatus::Ok);
        expect(b.m_title == std::string("✓ write_file src/a.cpp · +2 -1 · 1 hunk · 8ms"));
        expect(b.m_lines.empty());   // 第一阶段 compact 不展开 diff 全文
        expect(contains(b.m_copyText, "⎿  +2 -1 in 1 hunk"));
        expect(contains(b.m_copyText, "+新行"));
        expect(contains(b.m_copyText, "-旧行"));
        expect(b.m_copyText.find('\x1B') == std::string::npos);   // 预览行仍经净化
        expect(!contains(b.m_copyText, "RAWJSON"));
        expect(!b.m_detailTruncated);
        // tone-aware 详情（第二阶段）：摘要/context Muted，Added 绿 tone，Removed 红 tone；
        // 文案与纯文本 copyText 对应且同样净化（无 ESC）。
        expect(b.m_detailLines.size() == 4_ul);
        if (b.m_detailLines.size() == 4_ul) {
            expect(b.m_detailLines[0].m_tone == CLFViewTone::Muted);
            expect(b.m_detailLines[1].m_tone == CLFViewTone::Added);
            expect(b.m_detailLines[2].m_tone == CLFViewTone::Removed);
            expect(b.m_detailLines[3].m_tone == CLFViewTone::Muted);
            expect(b.m_detailLines[1].m_text.find('\x1B') == std::string::npos);
            expect(contains(b.m_detailLines[1].m_text, "\\x1B[31m"));
            expect(b.m_detailLines[1].m_text == std::string("+新行\\x1B[31m"));
        }

        CLFViewBlock t = produce(true);
        expect(contains(t.m_title, "✓ write_file src/a.cpp"));
        expect(!contains(t.m_title, "+5"));
        expect(!contains(t.m_title, "hunk"));
        expect(contains(t.m_copyText, "+partial only"));
        expect(!contains(t.m_copyText, "RAWJSON"));
        expect(t.m_detailTruncated);
        expect(t.m_detailTruncateReason == std::string("后端截断"));
        expect(t.m_detailLines.size() == 2_ul);
        if (t.m_detailLines.size() == 2_ul) {
            expect(t.m_detailLines[0].m_tone == CLFViewTone::Muted);
            expect(t.m_detailLines[1].m_tone == CLFViewTone::Added);
            expect(t.m_detailLines[1].m_text == std::string("+partial only"));
        }
    };

    "大diff折叠认证：仅未截断/样式对齐/完整预览计数一致且C>24才开启；详情用未裁剪完整预览，旧预览路径不改"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        auto produce = [](int added, int removed, std::size_t fullCount,
                          bool truncated, bool aligned) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-fold", "c-fold", "write_file", "big.txt"));
            CLFAgentEvent ev = toolFinished("t-fold", "c-fold", "write_file", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_diffAdded = added;
            m.m_diffRemoved = removed;
            m.m_diffHunks = 1;
            m.m_diffTruncated = truncated;
            for (std::size_t i = 0; i < fullCount; ++i) {
                m.m_diffFullLines.push_back("  " + std::to_string(i + 1)
                    + (i < static_cast<std::size_t>(added) ? " + full-" : " - full-")
                    + std::to_string(i));
                if (aligned) m.m_diffFullLineStyles.push_back(i < static_cast<std::size_t>(added) ? 1 : 2);
            }
            // C>24 时模拟旧32行显示裁剪预览只保留前5条；旧小diff认证必然失败。
            // C≤24 保留旧预览可认证的小diff路径以钉住边界不折叠。
            const std::size_t previewCount = fullCount <= 24 ? fullCount : 5;
            for (std::size_t i = 0; i < previewCount && i < fullCount; ++i) {
                m.m_diffLines.push_back(m.m_diffFullLines[i]);
                m.m_diffLineStyles.push_back(i < static_cast<std::size_t>(added) ? 1 : 2);
            }
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"raw":"RAWJSON-MUST-NOT-LEAK"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };

        const CLFViewBlock ok = produce(13, 12, 25, false, true);
        expect(ok.m_compactDiffFolded);
        expect(!ok.m_compactDetailVisible);
        expect(!ok.m_detailTruncated);
        expect(ok.m_detailLines.size() == 25_ul);
        expect(contains(ok.m_copyText, "full-24"));
        expect(contains(ok.m_copyText, "full-0"));
        expect(!contains(ok.m_copyText, "RAWJSON"));
        if (!ok.m_detailLines.empty()) {
            expect(ok.m_detailLines[0].m_tone == CLFViewTone::Added);
            expect(ok.m_detailLines[12].m_tone == CLFViewTone::Added);
            expect(ok.m_detailLines[13].m_tone == CLFViewTone::Removed);
        }

        // C=24 不进入大diff折叠（旧路径仍由 m_diffLines 的完整小diff认证决定）。
        const CLFViewBlock boundary = produce(12, 12, 24, false, true);
        expect(!boundary.m_compactDiffFolded);
        expect(boundary.m_compactDetailVisible);   // C=24 仍走旧小diff全显路径
        expect(boundary.m_detailLines.size() == 24_ul);

        // 截断 / 样式未对齐 / 完整预览计数不一致：不认证，回退旧预览详情。
        for (const CLFViewBlock& bad : {produce(13, 12, 25, true, true),
                                        produce(13, 12, 25, false, false),
                                        produce(13, 12, 24, false, true)}) {
            expect(!bad.m_compactDiffFolded);
            expect(!bad.m_compactDetailVisible);
        }

        // 截断但后端仍给了样式对齐的未裁剪 retained 详情：compact 仍只标题，
        // Ctrl+O/verbose 的 detailLines/copyText 改用完整 retained 而不再是旧5行裁剪。
        const CLFViewBlock retained = produce(13, 12, 25, true, true);
        expect(!retained.m_compactDiffFolded);
        expect(!retained.m_compactDetailVisible);
        expect(retained.m_title.find(" · 已截断") != std::string::npos);
        expect(retained.m_detailTruncated);
        expect(retained.m_detailTruncateReason == std::string("后端截断"));
        expect(retained.m_detailLines.size() == 25_ul);
        expect(contains(retained.m_copyText, "full-24"));
        expect(retained.m_detailLines.size() > 5_ul);   // 不再只旧32行显示裁剪预览
        // 样式未对齐时不能把 fullLines 当详情：仍回退旧预览（5条）。
        const CLFViewBlock retainedUnusable = produce(13, 12, 25, true, false);
        expect(retainedUnusable.m_detailLines.size() == 5_ul);
        // 无任何 diff 行（>3000源行/>500KB时CLFDiff空返回）也须在标题/详情标截断。
        const CLFViewBlock noLines = produce(0, 0, 0, true, true);
        expect(noLines.m_title == std::string("✓ write_file big.txt · 已截断"));
        expect(noLines.m_detailTruncated);
        expect(noLines.m_detailTruncateReason == std::string("后端截断"));
    };

    "写操作事实 create/update：成功 create 标题用「新建」、空文件显示·空文件；update/失败/旧元数据保持 write_file 原标题"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        auto produce = [](const std::string& operation, CLFToolOutcome outcome,
                          int added, int removed, int hunks) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-op", "c-op", "write_file", "new.txt"));
            CLFAgentEvent ev = toolFinished("t-op", "c-op", "write_file", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = outcome;
            m.m_operation = operation;
            m.m_path = "new.txt";
            m.m_diffAdded = added;
            m.m_diffRemoved = removed;
            m.m_diffHunks = hunks;
            if (added > 0) {
                m.m_diffLines = {"  4 + NEW-LINE"};
                m.m_diffLineStyles = {1};
            }
            ev.m_toolOutcome = m;
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };

        const CLFViewBlock created = produce("create", CLFToolOutcome::Success, 1, 0, 1);
        expect(created.m_title == std::string("✓ 新建 new.txt · +1 -0 · 1 hunk"));
        expect(created.m_actionText == std::string("⚙ write_file new.txt"));
        expect(created.m_status == CLFViewBlockStatus::Ok);
        expect(created.m_compactDetailVisible);   // 小新建 diff 仍可默认显示新增行

        const CLFViewBlock empty = produce("create", CLFToolOutcome::Success, 0, 0, 0);
        expect(empty.m_title == std::string("✓ 新建 new.txt · 空文件"));
        expect(!empty.m_compactDetailVisible);
        expect(!empty.m_compactDiffFolded);
        expect(empty.m_detailLines.empty());

        const CLFViewBlock updated = produce("update", CLFToolOutcome::Success, 1, 0, 1);
        expect(updated.m_title == std::string("✓ write_file new.txt · +1 -0 · 1 hunk"));
        const CLFViewBlock failedCreate = produce("create", CLFToolOutcome::Failure, 1, 0, 1);
        expect(failedCreate.m_title.find("新建") == std::string::npos);
        expect(failedCreate.m_title.find("write_file new.txt") != std::string::npos);
        const CLFViewBlock legacy = produce("", CLFToolOutcome::Success, 1, 0, 1);
        expect(legacy.m_title == std::string("✓ write_file new.txt · +1 -0 · 1 hunk"));
    };

    "web_fetch 正式摘要：HTTP 状态/实际 body 大小/二进制/已截断；未知字段省略，不猜最终 URL"_test = [] {
        using CLF::CLFTypes::CLFToolOutcome;
        using CLF::CLFTypes::CLFToolFailureKind;
        auto produce = [](int status, long long bytes, bool binary, bool truncated) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-web", "c-web", "web_fetch", "https://example.com/docs"));
            CLFAgentEvent ev = toolFinished("t-web", "c-web", "web_fetch", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
            m.m_durationMs = 42;
            m.m_webHttpStatus = status;
            m.m_webBodyBytes = bytes;
            m.m_webBinary = binary;
            m.m_webTruncated = truncated;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"status":200,"body":"SECRET-BODY"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };
        CLFViewBlock b = produce(200, 1200, false, false);
        expect(b.m_title == std::string("✓ web_fetch https://example.com/docs · HTTP 200 · 1.2 KB · 42ms"));
        expect(b.m_lines.empty());   // compact 不内联 body
        expect(!b.m_detailTruncated);

        b = produce(206, 512, true, true);
        expect(b.m_title == std::string("✓ web_fetch https://example.com/docs · HTTP 206 · 512 B · 二进制 · 已截断 · 42ms"));
        b = produce(-1, -1, false, false);   // 缺失字段全部省略，不造 0/200
        expect(b.m_title == std::string("✓ web_fetch https://example.com/docs · 42ms"));
    };

    "search_content 正式摘要：仅后端权威matched lines/files；完整精确、零命中0；不完整≥下界+部分结果；未知省略"_test = [] {
        auto produce = [](int lines, int files, bool complete) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-search", "c-search", "search_content", "needle src"));
            CLFAgentEvent ev = toolFinished("t-search", "c-search", "search_content", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_searchMatchedLineCount = lines;
            m.m_searchMatchedFileCount = files;
            m.m_searchCountsComplete = complete;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"content":"RAWJSON-MUST-NOT-SHOW"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };
        expect(produce(9, 3, true).m_title == std::string("✓ search_content needle src · 9 处命中 · 3 个文件"));
        expect(produce(500, 12, false).m_title == std::string("✓ search_content needle src · ≥500 处命中 · ≥12 个文件 · 部分结果"));
        expect(produce(0, 0, true).m_title == std::string("✓ search_content needle src · 0 处命中"));
        expect(produce(0, 0, false).m_title == std::string("✓ search_content needle src · 部分结果"));
        expect(produce(-1, -1, false).m_title == std::string("✓ search_content needle src"));
        for (const auto& b : {produce(9, 3, true), produce(-1, -1, false)})
            expect(b.m_lines.empty());
    };

    "list_directory 正式摘要：后端解析的实际返回条目数；truncated→≥N下界；未知/失败省略不造"_test = [] {
        auto produce = [](int count, bool truncated, bool complete) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-list", "c-list", "list_directory", "src"));
            CLFAgentEvent ev = toolFinished("t-list", "c-list", "list_directory", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            m.m_listEntryCount = count;
            m.m_listTruncated = truncated;
            m.m_listCountsComplete = complete;
            ev.m_toolOutcome = m;
            ev.m_summary = R"({"success":true,"content":"RAWJSON-MUST-NOT-SHOW"})";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };
        expect(produce(3, false, true).m_title == std::string("✓ list_directory src · 3 项"));
        expect(produce(2, true, true).m_title == std::string("✓ list_directory src · ≥2 项"));
        expect(produce(0, false, true).m_title == std::string("✓ list_directory src · 0 项"));   // 真空目录合法0
        expect(produce(-1, false, false).m_title == std::string("✓ list_directory src"));
        expect(produce(9, false, false).m_title == std::string("✓ list_directory src"));   // 计数未知/未完成不造
        for (const auto& b : {produce(3, false, true), produce(-1, false, false)})
            expect(b.m_lines.empty());   // compact不内联目录原文/表单仍摘要
    };

    "run_command_background 启动事实：成功→标题已启动taskId、Ctrl+O详情可读非raw JSON；缺事实不造"_test = [] {
        auto produce = [](bool known) -> CLFViewBlock {
            CLFUiProjector p;
            p.project(toolStarted("t-bg", "c-bg", "run_command_background", "cmd /c echo ok"));
            CLFAgentEvent ev = toolFinished("t-bg", "c-bg", "run_command_background", true);
            CLF::CLFTypes::CLFToolOutcomeMeta m;
            m.m_outcome = CLF::CLFTypes::CLFToolOutcome::Success;
            if (known) {
                m.m_bgLaunchKnown = true;
                m.m_bgTaskId = "job-test-1";
                m.m_bgContent = "started background command job-test-1 (cmd /c echo ok)";
            }
            ev.m_toolOutcome = m;
            ev.m_summary = R"json({"content":"started background command job-test-1 (cmd /c echo ok)","success":true,"taskId":"job-test-1"})json";
            auto out = p.project(ev);
            expect(out.size() == 1_ul);
            return out.empty() ? CLFViewBlock{} : out[0].m_block;
        };
        const CLFViewBlock ok = produce(true);
        expect(ok.m_title == std::string("✓ run_command_background cmd /c echo ok · 已启动 job-test-1"));
        expect(ok.m_copyText.find("已启动后台任务 job-test-1") == 0u);
        expect(ok.m_copyText.find("started background command job-test-1") != std::string::npos);
        expect(ok.m_copyText.find("\"success\":true") == std::string::npos);   // 不再铺raw JSON
        const CLFViewBlock legacy = produce(false);
        expect(legacy.m_title == std::string("✓ run_command_background cmd /c echo ok"));
        expect(legacy.m_copyText.find("\"success\":true") != std::string::npos);   // 旧回退保持
    };
};

int main() {}
