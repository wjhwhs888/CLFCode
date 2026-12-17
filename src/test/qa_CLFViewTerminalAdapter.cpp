// qa_CLFViewTerminalAdapter.cpp — V1-C 接线第一阶段：bus→projector→store→renderer→CLFTerminal view 层
// 另验证 legacy adapter suppressTranscript 后不再写转录文本（避免 rich 双打）。

#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFTUI/CLFAnsi.hpp"
#include "CLFTUI/CLFTerminal.hpp"
#include "CLFTUI/CLFTerminalEventAdapter.hpp"
#include "CLFTUI/CLFViewTerminalAdapter.hpp"
#include "CLFView/CLFViewText.hpp"
#include "CLFTypes/CLFEvents.hpp"

using namespace boost::ut;
using CLF::CLFTUI::CLFTerminal;
using CLF::CLFTUI::CLFViewTerminalAdapter;
using CLF::CLFTUI::CLFTerminalEventAdapter;
using CLF::CLFTypes::CLFAgentEvent;
using CLF::CLFTypes::CLFEventBus;
using CLF::CLFTypes::CLFEventType;
using CLF::CLFTypes::ChannelPolicy;
using CLF::CLFTypes::CLFToolOutcome;
using CLF::CLFTypes::CLFToolOutcomeMeta;
using CLF::CLFTypes::CLFToolInvocationMeta;

namespace {

void send(CLFEventBus& bus, const CLFAgentEvent& ev) {
    bus.publish(ev);
    bus.drainAll();
}

CLFAgentEvent started(const std::string& turn, const std::string& text) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::TurnStarted; ev.m_turnId = turn; ev.m_text = text;
    return ev;
}
CLFAgentEvent delta(const std::string& turn, const std::string& text) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::ContentDelta; ev.m_turnId = turn; ev.m_text = text;
    return ev;
}
CLFAgentEvent finished(const std::string& turn, const std::string& text) {
    CLFAgentEvent ev; ev.m_type = CLFEventType::TurnFinished; ev.m_turnId = turn; ev.m_text = text;
    return ev;
}

bool containsLine(const std::vector<std::string>& lines, const std::string& needle) {
    for (const auto& l : lines) if (l.find(needle) != std::string::npos) return true;
    return false;
}

} // anonymous namespace

const boost::ut::suite<"CLFViewTerminalAdapter"> tests = [] {
    "bus→视图转录层：用户/流式/最终替换端到端可见，整体替换不重复"_test = [] {
        CLFEventBus bus{false};
        CLFTerminal terminal;
        CLFViewTerminalAdapter adapter(&bus, &terminal, /*colorEnabled=*/false);

        send(bus, started("t1", "hello"));
        auto lines = terminal.contentSnapshot().lines;
        expect(lines.size() == 1_ul);
        expect(lines.size() == 1_ul && lines[0] == std::string("> hello"));   // 无色→ASCII 前缀
        expect(adapter.store().blockCount() == 1_ul);

        send(bus, delta("t1", "你"));
        lines = terminal.contentSnapshot().lines;
        expect(lines.size() == 2_ul);
        expect(lines.size() == 2_ul && lines[1] == std::string("你"));
        send(bus, delta("t1", "好"));
        lines = terminal.contentSnapshot().lines;
        expect(lines.size() == 2_ul && lines[1] == std::string("你好"));   // 同块流式追加，未新增行块

        send(bus, finished("t1", "你好\n世界"));
        lines = terminal.contentSnapshot().lines;
        expect(lines.size() == 3_ul);   // 用户 + 最终助手两行；旧流式预览被替换而非追加
        expect(lines.size() == 3_ul && lines[0] == std::string("> hello"));
        expect(lines.size() == 3_ul && lines[1] == std::string("你好"));
        expect(lines.size() == 3_ul && lines[2] == std::string("世界"));
        expect(adapter.store().blockCount() == 2_ul);

        // 终态后迟到 delta：projector 忽略，视图不变
        send(bus, delta("t1", "late"));
        expect(terminal.contentSnapshot().lines.size() == 3_ul);

        adapter.reset();
        expect(terminal.contentSnapshot().lines.empty());
        expect(adapter.store().blockCount() == 0_ul);
    };

    "typed tool outcome / read_file 摘要 / 瞬态槽 经 bus 进入视图转录层"_test = [] {
        CLFEventBus bus{false};
        CLFTerminal terminal;
        CLFViewTerminalAdapter adapter(&bus, &terminal, false);

        CLFAgentEvent ts;
        ts.m_type = CLFEventType::ToolStarted;
        ts.m_turnId = "t2"; ts.m_callId = "c1"; ts.m_name = "read_file"; ts.m_argsPreview = "a.txt";
        send(bus, ts);
        auto lines = terminal.contentSnapshot().lines;
        // 运行中只显示中性主命令/动作行；无色模式工具图标ASCII fallback为[tool]。
        expect(lines.size() == 1_ul && lines[0] == std::string("[tool] read_file a.txt"));
        CLFAgentEvent tf;
        tf.m_type = CLFEventType::ToolFinished;
        tf.m_turnId = "t2"; tf.m_callId = "c1"; tf.m_name = "read_file"; tf.m_ok = true;
        CLFToolOutcomeMeta meta;
        meta.m_outcome = CLFToolOutcome::Success;
        meta.m_readStartLine = 1; meta.m_readEndLine = 2; meta.m_readReturnedLineCount = 2;
        meta.m_readSizeBytes = 10;
        tf.m_toolOutcome = meta;
        send(bus, tf);
        lines = terminal.contentSnapshot().lines;
        expect(lines.size() == 2_ul);
        expect(lines.size() == 2_ul && lines[0] == std::string("[tool] read_file a.txt"));
        expect(lines.size() == 2_ul && lines[1] == std::string("[OK] read_file a.txt:1-2 · 2 行 · 10 B"));
        expect(adapter.store().blockCount() == 1_ul);

        // TurnError TransientStatus：只在视图末尾出现一行瞬态提示，不新增块
        send(bus, started("t3", "q"));
        CLFAgentEvent retry;
        retry.m_type = CLFEventType::TurnError;
        retry.m_turnId = "t3";
        retry.m_text = "\n⚠ retry 1/3\n";
        retry.m_noticeClass = CLF::CLFTypes::CLFNoticeClass::TransientStatus;
        send(bus, retry);
        lines = terminal.contentSnapshot().lines;
        expect(lines.size() >= 2_ul);
        expect(containsLine(lines, "⚠ retry 1/3"));
        expect(adapter.store().blockCount() == 2_ul);   // 仍是 tool + user（瞬态不建块）

        send(bus, finished("t3", "done"));
        lines = terminal.contentSnapshot().lines;
        expect(!containsLine(lines, "⚠ retry 1/3"));   // 成功终态清槽
        expect(containsLine(lines, "done"));
    };

    "legacy adapter suppressTranscript=true：不写转录文本（防 rich 双打），rich 层独占"_test = [] {
        // 仅 legacy suppress：ContentDelta/Tool/TurnFinished/Interrupted 均不写内容缓冲
        CLFEventBus bus{false};
        CLFTerminal terminal;
        CLFTerminalEventAdapter legacy(&bus, &terminal, nullptr, /*renderToOutput=*/true,
                                       /*suppressTranscript=*/true);
        send(bus, started("t1", "hi"));
        send(bus, delta("t1", "assistant text"));
        CLFAgentEvent tool;
        tool.m_type = CLFEventType::ToolFinished; tool.m_turnId = "t1"; tool.m_callId = "c1";
        tool.m_name = "read_file"; tool.m_displayResult = "  ✓ legacy\n"; tool.m_ok = true;
        send(bus, tool);
        send(bus, finished("t1", "assistant text"));
        CLFAgentEvent intr; intr.m_type = CLFEventType::Interrupted; intr.m_turnId = "t1";
        send(bus, intr);
        auto snap = terminal.contentSnapshot();
        expect(snap.lines.empty());
        expect(snap.statusKind == CLF::CLFTypes::ICLFOutput::StatusKind::Warn);

        // legacy suppress + rich adapter 同挂一条 bus：只有 rich 的视图转录层有内容
        CLFEventBus bus2{false};
        CLFTerminal terminal2;
        CLFTerminalEventAdapter legacy2(&bus2, &terminal2, nullptr, true, true);
        CLFViewTerminalAdapter view2(&bus2, &terminal2, false);
        send(bus2, started("t2", "hi"));
        send(bus2, delta("t2", "only-once"));
        send(bus2, finished("t2", "only-once"));
        auto snap2 = terminal2.contentSnapshot();
        expect(snap2.lines.size() == 2_ul);
        expect(snap2.lines.size() == 2_ul && snap2.lines[0] == std::string("> hi"));
        expect(snap2.lines.size() == 2_ul && snap2.lines[1] == std::string("only-once"));
        int occurrences = 0;
        for (const auto& l : snap2.lines) if (l == std::string("only-once")) ++occurrences;
        expect(occurrences == 1);
    };

    "rich 模式 finishProgress：抑制 legacy 批量摘要入基础缓冲、清 progress；析构恢复标志；legacy 仍写"_test = [] {
        CLFTerminal terminal;
        expect(!terminal.isRichViewEnabled());
        {
            CLFEventBus bus{false};
            CLFViewTerminalAdapter adapter(&bus, &terminal, false);
            expect(terminal.isRichViewEnabled());
            terminal.showProgress({"  ⎿ read_file"});
            terminal.finishProgress("● thought for 0s，1 工具\n  ↳ read_file(VERSION)\n");
            auto snap = terminal.contentSnapshot();
            expect(snap.lines.empty());        // 不写 legacy 批量摘要（它会排在全部 view 行之前）
            expect(snap.progressLines.empty()); // progress 仍清理
        }
        expect(!terminal.isRichViewEnabled()); // adapter 析构恢复

        // legacy 路径保持原行为
        CLFTerminal legacyTerminal;
        legacyTerminal.finishProgress("● thought legacy summary\n");
        auto legacySnap = legacyTerminal.contentSnapshot();
        expect(legacySnap.lines.size() == 1_ul);
        expect(legacySnap.lines.size() == 1_ul
               && legacySnap.lines[0] == std::string("● thought legacy summary"));
    };

    "助手正文默认compact已完整换行；Ctrl+O detailed 同store/revision重渲，纯助手转录不丢尾且两投影一致；切回恢复"_test = [] {
        CLFEventBus bus{false};
        CLFTerminal terminal;
        CLFViewTerminalAdapter adapter(&bus, &terminal, false);

        std::string longAnswer(1000, 'A');
        longAnswer += "ZZZTAIL";
        send(bus, started("td", "hi"));
        send(bus, finished("td", longAnswer));
        const std::vector<std::string> compactLines = terminal.contentSnapshot().lines;
        // 运行实测截图修复：用户短行1行 + 助手长文默认自动换行多行，尾部无损。
        expect(compactLines.size() > 2_ul);
        const std::string compactJoined = compactLines.empty() ? "" :
            [&] { std::string s; for (const auto& l : compactLines) s += l + "\n"; return s; }();
        expect(compactJoined.find("ZZZTAIL") != std::string::npos);   // 默认compact不截助手正文尾部
        expect(compactJoined.find("AAAAA") != std::string::npos);
        for (const auto& l : compactLines) expect(CLF::CLFView::CLFViewText::displayWidth(l) <= 80);
        const std::size_t blocksBefore = adapter.store().blockCount();
        const auto revBefore = adapter.store().revision();
        expect(blocksBefore == 2_ul);

        expect(adapter.toggleDetailed());
        expect(adapter.isDetailed());
        auto detailed = terminal.contentSnapshot().lines;
        expect(detailed == compactLines);   // 助手两投影均已完整换行；Ctrl+O仍重渲同一store
        std::string detailedJoined;
        for (const auto& l : detailed) detailedJoined += l + "\n";
        expect(detailedJoined.find("ZZZTAIL") != std::string::npos);   // 不丢尾
        expect(detailedJoined.find("AAAAA") != std::string::npos);
        expect(adapter.store().blockCount() == blocksBefore);   // 同一 store，不产生第二套块
        expect(adapter.store().revision() == revBefore);

        // 再切回 compact：恢复同样行集合，store 未变
        expect(!adapter.toggleDetailed());
        expect(!adapter.isDetailed());
        expect(terminal.contentSnapshot().lines == compactLines);
        expect(adapter.store().blockCount() == blocksBefore);
        expect(adapter.store().revision() == revBefore);

        // detailed 状态下新事件仍按 detailed 重渲染（状态不丢）
        expect(adapter.toggleDetailed());
        send(bus, started("td2", "next"));
        auto after = terminal.contentSnapshot().lines;
        expect(after.size() > detailed.size());   // 新增 user 行在 detailed 视图
        expect(adapter.isDetailed());
        adapter.setDetailed(false);
        expect(!adapter.isDetailed());
        expect(terminal.contentSnapshot().lines.size() == compactLines.size() + 1u);
    };

    "adapter verbose 启动期 bool：工具 copyText 实时内联；默认 compact 不显示"_test = [] {
        CLFEventBus bus{false};
        CLFTerminal terminal;
        CLFViewTerminalAdapter adapter(&bus, &terminal, false, /*verbose=*/true);
        send(bus, started("tv", "hi"));
        CLFAgentEvent ts;
        ts.m_type = CLFEventType::ToolStarted; ts.m_turnId = "tv"; ts.m_callId = "cv";
        ts.m_name = "probe_tool"; ts.m_argsPreview = "target";
        send(bus, ts);
        CLFAgentEvent tf;
        tf.m_type = CLFEventType::ToolFinished; tf.m_turnId = "tv"; tf.m_callId = "cv";
        tf.m_name = "probe_tool"; tf.m_ok = true; tf.m_summary = "RAWCOPY-VERBOSE-DATA";
        CLFToolOutcomeMeta meta; meta.m_outcome = CLFToolOutcome::Success;
        tf.m_toolOutcome = meta;
        send(bus, tf);
        auto snap = terminal.contentSnapshot().lines;
        bool sawInline = false;
        for (const auto& l : snap) if (l == std::string("  RAWCOPY-VERBOSE-DATA")) sawInline = true;
        expect(sawInline);   // verbose：工具标题行后实时内联缩进 copyText
        adapter.setDetailed(true);
        int count = 0;
        for (const auto& l : terminal.contentSnapshot().lines)
            if (l.find("RAWCOPY-VERBOSE-DATA") != std::string::npos) ++count;
        expect(count == 1);  // detailed+verbose 不重复
    };

    "rich 命令捕获：emitContent 暂存不进基础缓冲；endCommandCapture 返回原行并清空"_test = [] {
        CLFTerminal terminal;
        terminal.emitContent("banner\n");
        terminal.beginCommandCapture();
        terminal.emitContent("taskscheck · 运行中 · 7s\n");
        terminal.emitContent("\x1B[36m帮助行\x1B[0m\n");
        terminal.emitContent("tail-no-newline");
        auto captured = terminal.endCommandCapture();
        expect(captured.size() == 3_ul);
        if (captured.size() == 3_ul) {
            expect(captured[0] == std::string("taskscheck · 运行中 · 7s"));
            expect(captured[1] == std::string("\x1B[36m帮助行\x1B[0m"));
            expect(captured[2] == std::string("tail-no-newline"));
        }
        auto snap = terminal.contentSnapshot();
        expect(snap.lines.size() == 1_ul && snap.lines[0] == std::string("banner"));
        expect(terminal.endCommandCapture().empty());   // 非捕获态再次取为空
        terminal.emitContent("after\n");
        expect(terminal.contentSnapshot().lines.size() == 2_ul);   // 恢复普通基础缓冲路径
    };

    "CommandOutput 有序时间线：追加到已有转录之后、未来回合之前；剥 SGR 保留行；reset 清空且身份不复用"_test = [] {
        CLFEventBus bus{false};
        CLFTerminal terminal;
        CLFViewTerminalAdapter adapter(&bus, &terminal, false);
        send(bus, started("tcmd1", "hi"));
        send(bus, finished("tcmd1", "hello"));
        const auto before = terminal.contentSnapshot().lines;
        expect(before.size() == 2_ul);

        adapter.appendCommandOutput("\x1B[36m/tasks output\x1B[0m\r\n第二行\n");
        const auto after = terminal.contentSnapshot().lines;
        expect(after.size() == 4_ul);
        if (after.size() == 4_ul) {
            expect(after[0] == before[0] && after[1] == before[1]);
            expect(after[2] == std::string("/tasks output"));
            expect(after[3] == std::string("第二行"));
        }
        expect(adapter.store().blockCount() == 3_ul);
        expect(adapter.store().blocks()[2].m_kind == CLF::CLFView::CLFViewBlockKind::CommandOutput);
        expect(adapter.store().blocks()[2].m_status == CLF::CLFView::CLFViewBlockStatus::Ok);

        // 后续真实回合的 User/Assistant 追加在命令响应之后（不再被基础缓冲倒置）。
        send(bus, started("tcmd2", "next"));
        send(bus, finished("tcmd2", "world"));
        const auto nextTurn = terminal.contentSnapshot().lines;
        expect(nextTurn.size() == 6_ul);
        if (nextTurn.size() == 6_ul) {
            expect(nextTurn[2] == std::string("/tasks output"));
            expect(nextTurn[3] == std::string("第二行"));
            expect(nextTurn[4] == std::string("> next"));
            expect(nextTurn[5] == std::string("world"));
        }
        // Ctrl+O detailed 仍按时间线；CommandOutput 不加缩进/不重复
        adapter.toggleDetailed();
        const auto detailed = terminal.contentSnapshot().lines;
        int cmdCount = 0;
        for (const auto& l : detailed) if (l == std::string("/tasks output")) ++cmdCount;
        expect(cmdCount == 1);
        adapter.setDetailed(false);

        adapter.reset();
        expect(adapter.store().blockCount() == 0_ul);
        expect(terminal.contentSnapshot().lines.empty());
        adapter.appendCommandOutput("after reset\n");
        expect(adapter.store().blockCount() == 1_ul);
        expect(adapter.store().blocks()[0].m_blockId == std::string("command:2"));   // reset 不清 seq
        expect(terminal.contentSnapshot().lines.size() == 1_ul);
        expect(terminal.contentSnapshot().lines[0] == std::string("after reset"));
    };
};

int main() {}
