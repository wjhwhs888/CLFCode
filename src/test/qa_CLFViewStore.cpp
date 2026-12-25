// qa_CLFViewStore.cpp — UI V1-A 视图块存储（纯内存状态机）
// 对应《测试-UI界面信息显示优化》§2.3 UI-ID-01..07 与 §2.3 UI-TR-01..04 的
// Store 层 oracle（无需 FTXUI/后端）；渲染器/真实事件接线尚未实现，不宣称整条 PASS。

#include <boost/ut.hpp>

#include <string>

#include "CLFTUI/CLFViewStore.hpp"
#include "CLFView/CLFSubagentNoticeView.hpp"
#include "CLFTypes/CLFEncoding.hpp"

using namespace boost::ut;
using CLF::CLFTUI::CLFViewStore;
using namespace CLF::CLFView;

namespace {

CLFViewEvent makeEvent(CLFViewEventKind kind, const CLFViewBlock& block) {
    CLFViewEvent ev;
    ev.m_kind = kind;
    ev.m_block = block;
    return ev;
}

CLFViewBlock toolBlock(const std::string& turnId, const std::string& callId,
                       CLFViewBlockStatus status, const std::string& title) {
    CLFViewBlock b;
    b.m_blockId = "tool:" + callId;
    b.m_turnId = turnId;
    b.m_callId = callId;
    b.m_kind = CLFViewBlockKind::ToolInvocation;
    b.m_status = status;
    b.m_title = title;
    b.m_subtitle = "cwd=" + turnId + "/" + callId;
    return b;
}

CLFViewEvent deltaEvent(const std::string& turnId, const std::string& text,
                        CLFViewTone tone = CLFViewTone::Normal) {
    CLFViewEvent ev;
    ev.m_kind = CLFViewEventKind::AssistantDelta;
    ev.m_block.m_blockId = "assistant:" + turnId;
    ev.m_block.m_turnId = turnId;
    ev.m_block.m_kind = CLFViewBlockKind::Assistant;
    ev.m_text = text;
    ev.m_tone = tone;
    return ev;
}

CLFViewBlock assistantFinal(const std::string& turnId, const std::string& text,
                            CLFViewBlockStatus status = CLFViewBlockStatus::Ok) {
    CLFViewBlock b;
    b.m_blockId = "assistant:" + turnId;
    b.m_turnId = turnId;
    b.m_kind = CLFViewBlockKind::Assistant;
    b.m_status = status;
    b.m_title = "assistant";
    b.m_copyText = text;
    b.m_lines.push_back(CLFViewLine{text, CLFViewTone::Normal});
    return b;
}

CLFViewBlock errorBlock(const std::string& turnId, const std::string& blockId,
                        const std::string& text) {
    CLFViewBlock b;
    b.m_blockId = blockId;
    b.m_turnId = turnId;
    b.m_kind = CLFViewBlockKind::SystemNotice;   // FinalError 应归一为 Error
    b.m_status = CLFViewBlockStatus::Running;
    b.m_copyText = text;
    b.m_lines.push_back(CLFViewLine{text, CLFViewTone::Error});
    return b;
}

} // anonymous namespace

const boost::ut::suite<"CLFViewStore"> tests = [] {
    "UI-ID-01：Started→Finished 同 turn 就地收敛，工具卡数=1"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("turn-1", "call-1", CLFViewBlockStatus::Running, "⋯ read_file a.cpp"))));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 1_u64);
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Running);

        CLFViewBlock fin = toolBlock("turn-1", "call-1", CLFViewBlockStatus::Ok, "✓ read_file a.cpp");
        fin.m_lines.push_back(CLFViewLine{"done", CLFViewTone::Success});
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, fin)));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 2_u64);
        expect(s.blocks()[0].m_blockId == std::string("tool:call-1"));
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.blocks()[0].m_title == std::string("✓ read_file a.cpp"));
        expect(s.blocks()[0].m_lines.size() == 1_ul);
        expect(s.blocks()[0].m_lines[0].m_tone == CLFViewTone::Success);
    };

    "UI-ID-02：同态重复终态/重复 Started 幂等（块数、顺序、revision 不变）"_test = [] {
        CLFViewStore s;
        const CLFViewBlock opened = toolBlock("t1", "c1", CLFViewBlockStatus::Running, "run");
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened, opened)));
        expect(s.revision() == 1_u64);
        // 重复 Started 即使文案不同也不替换已存在块
        CLFViewBlock openedAgain = toolBlock("t1", "c1", CLFViewBlockStatus::Running, "different");
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockOpened, openedAgain)));
        expect(s.blocks()[0].m_title == std::string("run"));
        expect(s.revision() == 1_u64);

        const CLFViewBlock closed = toolBlock("t1", "c1", CLFViewBlockStatus::Ok, "✓ done");
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, closed)));
        expect(s.revision() == 2_u64);
        // 同一终态事件重复两次：幂等
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockClosed, closed)));
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockClosed, closed)));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 2_u64);
        expect(s.blocks()[0].m_title == std::string("✓ done"));
    };

    "UI-ID-03：终态后迟到 Updated/相反终态忽略；未知 ID Updated 不建幽灵块"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t1", "c1", CLFViewBlockStatus::Running, "run"))));
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            toolBlock("t1", "c1", CLFViewBlockStatus::Ok, "✓ done"))));
        expect(s.revision() == 2_u64);

        // 迟到 Updated（仍为 Running / 文案变化）不得复活或改内容
        CLFViewBlock late = toolBlock("t1", "c1", CLFViewBlockStatus::Running, "late");
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockUpdated, late)));
        // 第二次相反终态（Failed）不得翻转
        const CLFViewBlock opposite = toolBlock("t1", "c1", CLFViewBlockStatus::Failed, "✗ boom");
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockClosed, opposite)));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 2_u64);
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.blocks()[0].m_title == std::string("✓ done"));

        // 不存在 callId 的 Updated / Closed 均忽略（Closed 无 Started 的合法路径见 ID-04）
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockUpdated,
            toolBlock("t1", "ghost", CLFViewBlockStatus::Running, "ghost"))));
        expect(s.blockCount() == 1_ul);
        expect(s.findBlock("t1", "tool:ghost") == nullptr);
        expect(s.revision() == 2_u64);
    };

    "UI-ID-04：Finished 无 Started 直接终态块；Started 无 Finished 保持 Running 直至明确取消"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            toolBlock("t1", "direct", CLFViewBlockStatus::Ok, "✓ direct"))));
        expect(s.blockCount() == 1_ul);
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.revision() == 1_u64);

        CLFViewStore r;
        expect(r.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t2", "c2", CLFViewBlockStatus::Running, "run"))));
        CLFViewBlock progress = toolBlock("t2", "c2", CLFViewBlockStatus::Running, "run 2s");
        expect(r.apply(makeEvent(CLFViewEventKind::BlockUpdated, progress)));
        expect(r.blocks()[0].m_status == CLFViewBlockStatus::Running);
        expect(r.revision() == 2_u64);
        expect(r.apply(makeEvent(CLFViewEventKind::BlockClosed,
            toolBlock("t2", "c2", CLFViewBlockStatus::Cancelled, "⏹ cancelled"))));
        expect(r.blocks()[0].m_status == CLFViewBlockStatus::Cancelled);
        expect(r.revision() == 3_u64);
    };

    "UI-ID-05：两并行工具反序完成按 (turnId,callId) 独立收敛，顺序=开始顺序"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t1", "c1", CLFViewBlockStatus::Running, "c1 run"))));
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t1", "c2", CLFViewBlockStatus::Running, "c2 run"))));
        expect(s.blockCount() == 2_ul);
        expect(s.revision() == 2_u64);

        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            toolBlock("t1", "c2", CLFViewBlockStatus::Failed, "c2 failed"))));
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Running);
        expect(s.blocks()[1].m_status == CLFViewBlockStatus::Failed);
        expect(s.blocks()[0].m_title == std::string("c1 run"));
        expect(s.blocks()[1].m_title == std::string("c2 failed"));

        CLFViewBlock done1 = toolBlock("t1", "c1", CLFViewBlockStatus::Ok, "c1 ok");
        done1.m_lines.push_back(CLFViewLine{"c1-result", CLFViewTone::Normal});
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, done1)));
        expect(s.blockCount() == 2_ul);
        expect(s.revision() == 4_u64);
        expect(s.blocks()[0].m_blockId == std::string("tool:c1"));
        expect(s.blocks()[1].m_blockId == std::string("tool:c2"));
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.blocks()[0].m_lines.size() == 1_ul);
        expect(s.blocks()[1].m_lines.empty());
    };

    "UI-ID-06：同 callId 不同 turnId 两卡独立互不覆盖"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("turn-A", "c1", CLFViewBlockStatus::Running, "A run"))));
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("turn-B", "c1", CLFViewBlockStatus::Running, "B run"))));
        expect(s.blockCount() == 2_ul);
        expect(s.findBlock("turn-A", "tool:c1") != nullptr);
        expect(s.findBlock("turn-B", "tool:c1") != nullptr);

        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            toolBlock("turn-A", "c1", CLFViewBlockStatus::Ok, "A ok"))));
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.blocks()[1].m_status == CLFViewBlockStatus::Running);
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            toolBlock("turn-B", "c1", CLFViewBlockStatus::Failed, "B failed"))));
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.blocks()[1].m_status == CLFViewBlockStatus::Failed);
        expect(s.blockCount() == 2_ul);
        expect(s.revision() == 4_u64);
    };

    "UI-ID-07：assistant 流式 delta 同块追加；final 替换全文且不重复/不覆盖"_test = [] {
        CLFViewStore s;
        CLFViewEvent d1 = deltaEvent("turn-1", "你");
        d1.m_block.m_title = "assistant-live";
        expect(s.apply(d1));
        expect(s.apply(deltaEvent("turn-1", "好", CLFViewTone::Normal)));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 2_u64);
        const CLFViewBlock* live = s.findBlock("turn-1", "assistant:turn-1");
        expect(live != nullptr);
        expect(live->m_kind == CLFViewBlockKind::Assistant);
        expect(live->m_status == CLFViewBlockStatus::Streaming);
        expect(live->m_copyText == std::string("你好"));
        expect(live->m_lines.size() == 1_ul);
        expect(live->m_lines[0].m_text == std::string("你好"));
        expect(live->m_title == std::string("assistant-live"));

        const CLFViewBlock fin = assistantFinal("turn-1", "你好，世界！");
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, fin)));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 3_u64);
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(s.blocks()[0].m_copyText == std::string("你好，世界！"));
        expect(s.blocks()[0].m_lines.size() == 1_ul);
        expect(s.blocks()[0].m_lines[0].m_text == std::string("你好，世界！"));
        // 重复相同 final 幂等；冲突 final 以已接受为准；终态后 delta 忽略
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockClosed, fin)));
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            assistantFinal("turn-1", "冲突的另一全文"))));
        expect(!s.apply(deltaEvent("turn-1", "late")));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 3_u64);
        expect(s.blocks()[0].m_copyText == std::string("你好，世界！"));

        // 无任何 delta 的 final 直接成为唯一块
        CLFViewStore direct;
        expect(direct.apply(makeEvent(CLFViewEventKind::BlockClosed,
            assistantFinal("turn-x", "only final"))));
        expect(direct.blockCount() == 1_ul);
        expect(direct.blocks()[0].m_status == CLFViewBlockStatus::Ok);
        expect(direct.blocks()[0].m_copyText == std::string("only final"));
    };

    "UI-ID-07b：流式分片跨 UTF-8/控制序列不误伤；m_copyText 始终净化不外泄控制字节"_test = [] {
        CLFViewStore s;
        // 把一个 3 字节 UTF-8 汉字拆成两片：中间态可为替换符，合流后应恢复为「中」。
        expect(s.apply(deltaEvent("t-split", "\xE4")));
        expect(s.blocks()[0].m_copyText == std::string("\xEF\xBF\xBD"));
        expect(s.apply(deltaEvent("t-split", "\xB8\xAD")));
        expect(s.blocks()[0].m_copyText == std::string("\xE4\xB8\xAD"));
        expect(s.blockCount() == 1_ul);

        // ESC 与后续 [31m 跨 delta：输出为可见 \x1B[31m，无原始 ESC 字节。
        expect(s.apply(deltaEvent("t-split", "\x1B")));
        expect(s.blocks()[0].m_copyText == std::string("\xE4\xB8\xAD\\x1B"));
        expect(s.blocks()[0].m_copyText.find('\x1B') == std::string::npos);
        expect(s.apply(deltaEvent("t-split", "[31mred")));
        expect(s.blocks()[0].m_copyText == std::string("\xE4\xB8\xAD\\x1B[31mred"));
        expect(s.blocks()[0].m_copyText.find('\x1B') == std::string::npos);
        expect(s.blocks()[0].m_lines.size() == 1_ul);
        expect(s.blocks()[0].m_lines[0].m_text == s.blocks()[0].m_copyText);

        // final 全文替换并清 raw；重复 final 后仍保持净化终态
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed,
            assistantFinal("t-split", "最终"))));
        expect(s.blocks()[0].m_copyText == std::string("最终"));
        expect(s.blockCount() == 1_ul);

        // 直接以 delta 新建块也净化：单块 raw 控制字节不外泄
        CLFViewStore d;
        const std::string rawCtrl = std::string("\x1B[31mX") + std::string(1, '\0');
        expect(d.apply(deltaEvent("t-raw", rawCtrl)));
        expect(d.blocks()[0].m_copyText == std::string("\\x1B[31mX\\x00"));
        expect(d.blocks()[0].m_copyText.find('\x1B') == std::string::npos);
        expect(d.blocks()[0].m_copyText.find('\0') == std::string::npos);
    };

    "UI-TR-01/02/03：瞬态只入槽不改内容 revision；成功清槽只留一块；失败仅一个 FinalError"_test = [] {
        CLFViewStore s;
        CLFViewEvent transientEv;
        transientEv.m_kind = CLFViewEventKind::TransientStatus;
        transientEv.m_text = "⚠ 连接中断，重试 1/2";
        transientEv.m_tone = CLFViewTone::Warning;
        expect(!s.apply(transientEv));
        expect(s.blockCount() == 0_ul);
        expect(s.revision() == 0_u64);
        expect(s.transientStatus() == std::string("⚠ 连接中断，重试 1/2"));
        expect(s.transientTone() == CLFViewTone::Warning);

        transientEv.m_text = "⚠ 连接中断，重试 2/2";
        expect(!s.apply(transientEv));   // 多次瞬态只更新槽
        expect(s.blockCount() == 0_ul);
        expect(s.revision() == 0_u64);
        expect(s.transientStatus() == std::string("⚠ 连接中断，重试 2/2"));

        // 成功重试的最终回答：清瞬态槽、只落一个成功块
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, assistantFinal("t-ok", "最终成功回答"))));
        expect(s.transientStatus().empty());
        expect(s.transientTone() == CLFViewTone::Normal);
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 1_u64);
        expect(s.blocks()[0].m_status == CLFViewBlockStatus::Ok);

        // 重试耗尽：瞬态 + FinalError 只落一个 Error/Failed 块
        CLFViewStore f;
        expect(!f.apply(transientEv));
        CLFViewBlock err = errorBlock("t-fail", "error:t-fail", "致命错误：重试耗尽");
        CLFViewEvent finalErr = makeEvent(CLFViewEventKind::FinalError, err);
        expect(f.apply(finalErr));
        expect(f.transientStatus().empty());
        expect(f.blockCount() == 1_ul);
        expect(f.revision() == 1_u64);
        expect(f.blocks()[0].m_kind == CLFViewBlockKind::Error);
        expect(f.blocks()[0].m_status == CLFViewBlockStatus::Failed);
        expect(f.blocks()[0].m_copyText == std::string("致命错误：重试耗尽"));
        // 重复 FinalError 同 key 幂等
        expect(!f.apply(finalErr));
        expect(f.blockCount() == 1_ul);
        expect(f.revision() == 1_u64);
    };

    "UI-TR-04（Store 部分）：相同内容 Updated/重复事件不推进内容 revision"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t1", "c1", CLFViewBlockStatus::Running, "run"))));
        expect(s.revision() == 1_u64);
        const CLFViewBlock same = s.blocks()[0];
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockUpdated, same)));
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockUpdated, same)));
        expect(s.revision() == 1_u64);
        expect(s.blockCount() == 1_ul);

        CLFViewBlock changed = same;
        changed.m_subtitle = "elapsed 1s";
        expect(s.apply(makeEvent(CLFViewEventKind::BlockUpdated, changed)));
        expect(s.revision() == 2_u64);
        expect(s.blocks()[0].m_subtitle == std::string("elapsed 1s"));
        // 再次相同更新仍不推进
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockUpdated, changed)));
        expect(s.revision() == 2_u64);
    };

    "DET-07 Store 详情预算：单块 256KiB（UTF-8 安全）→ 标 truncated；全 store 8MiB 超限淘汰最旧详情"_test = [] {
        CLFViewStore single;
        CLFViewBlock big = toolBlock("t1", "c1", CLFViewBlockStatus::Ok, "✓ tool");
        // 在 256KiB 边界故意放一个 3 字节汉字，要求截断后仍是合法 UTF-8 且 ≤上限。
        big.m_copyText = std::string(CLFUiLimits::kDetailMaxBytesPerBlock - 1, 'A') + "中TAIL";
        big.m_detailLines.push_back(CLFViewLine{"TONE-OVERFLOW", CLFViewTone::Added});
        big.m_compactDiffFolded = true;
        expect(single.apply(makeEvent(CLFViewEventKind::BlockClosed, big)));
        const CLFViewBlock& capped = single.blocks()[0];
        expect(capped.m_copyText.size() <= CLFUiLimits::kDetailMaxBytesPerBlock);
        expect(capped.m_detailTruncated);
        expect(capped.m_detailTruncateReason == std::string("单块上限"));
        expect(CLF::CLFCore::CLFEncoding::isValidUtf8(capped.m_copyText));
        expect(capped.m_copyText.find("TAIL") == std::string::npos);
        expect(capped.m_detailLines.empty());   // 结构化着色行不得越过裁剪预算保留全文
        expect(!capped.m_compactDiffFolded);    // 折叠资格随详情一起清除，不残留
        expect(capped.m_title == std::string("✓ tool"));   // 摘要/块仍在

        // 预算内的 tone-aware 详情行保留并参与幂等比较。
        CLFViewStore toneStore;
        CLFViewBlock toned = toolBlock("tt", "ct", CLFViewBlockStatus::Ok, "✓ toned");
        toned.m_copyText = "detail";
        toned.m_detailLines.push_back(CLFViewLine{"+added", CLFViewTone::Added});
        expect(toneStore.apply(makeEvent(CLFViewEventKind::BlockClosed, toned)));
        expect(toneStore.blocks()[0].m_detailLines.size() == 1_ul);
        expect(toneStore.blocks()[0].m_detailLines[0].m_tone == CLFViewTone::Added);
        CLFViewBlock tonedDifferent = toned;
        tonedDifferent.m_detailLines[0].m_tone = CLFViewTone::Removed;
        // 终态冻结优先：Closed 后即使 tone-aware 详情不同也不得被后续事件改写。
        expect(!toneStore.apply(makeEvent(CLFViewEventKind::BlockClosed, tonedDifferent)));
        expect(toneStore.revision() == 1_u64);
        expect(toneStore.blocks()[0].m_detailLines[0].m_tone == CLFViewTone::Added);

        CLFViewStore many;
        const std::string full(CLFUiLimits::kDetailMaxBytesPerBlock, 'A');
        for (int i = 0; i < 33; ++i) {
            CLFViewBlock b = toolBlock("t1", "c" + std::to_string(i), CLFViewBlockStatus::Ok, "✓ tool");
            b.m_copyText = full;
            b.m_detailLines.push_back(CLFViewLine{"TONE-FULL", CLFViewTone::Removed});
            b.m_compactDiffFolded = true;
            expect(many.apply(makeEvent(CLFViewEventKind::BlockClosed, b)));
        }
        expect(many.blockCount() == 33_ul);
        // 32 块=8MiB 恰好，第33块触发从最旧开始丢详情：仅最旧块 c0 被淘汰。
        expect(many.blocks()[0].m_copyText.empty());
        expect(many.blocks()[0].m_detailLines.empty());
        expect(!many.blocks()[0].m_compactDiffFolded);
        expect(many.blocks()[0].m_detailTruncated);
        expect(many.blocks()[0].m_detailTruncateReason == std::string("显示上限"));
        expect(many.blocks()[0].m_title == std::string("✓ tool"));
        expect(many.blocks()[1].m_copyText.size() == CLFUiLimits::kDetailMaxBytesPerBlock);
        expect(many.blocks()[1].m_detailLines.size() == 1_ul);   // 未超限的结构化行保留
        expect(!many.blocks()[1].m_detailTruncated);
        expect(many.blocks()[32].m_copyText.size() == CLFUiLimits::kDetailMaxBytesPerBlock);
        expect(!many.blocks()[32].m_detailTruncated);
        std::size_t total = 0;
        for (const auto& b : many.blocks()) total += b.m_copyText.size();
        expect(total <= CLFUiLimits::kDetailMaxBytesPerStore);
        // 被淘汰块重复同内容终态仍幂等；新块不再需要额外淘汰（已回到预算内）
        expect(!many.apply(makeEvent(CLFViewEventKind::BlockClosed, many.blocks()[0])));
        expect(many.revision() == 33_u64);
    };

    "V1-A reset：清块/索引/内容 revision/瞬态；同身份可重新从 revision 1 开始"_test = [] {
        CLFViewStore s;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t1", "c1", CLFViewBlockStatus::Running, "run"))));
        CLFViewEvent tev;
        tev.m_kind = CLFViewEventKind::TransientStatus;
        tev.m_text = "retry";
        s.apply(tev);
        s.reset();
        expect(s.blockCount() == 0_ul);
        expect(s.revision() == 0_u64);
        expect(s.transientStatus().empty());
        expect(s.findBlock("t1", "tool:c1") == nullptr);
        expect(s.apply(makeEvent(CLFViewEventKind::BlockOpened,
            toolBlock("t1", "c1", CLFViewBlockStatus::Running, "run2"))));
        expect(s.blockCount() == 1_ul);
        expect(s.revision() == 1_u64);
        expect(s.blocks()[0].m_title == std::string("run2"));
    };

    "§13.6 noticeId幂等：同taskId+终态码重复提交（耗时/文案变化）只一块不改；不同终态码为另一块"_test = [] {
        CLFViewStore s;
        CLFSubagentNoticeInput in;
        in.m_taskId = "sub-xyz"; in.m_name = "review"; in.m_text = "first body";
        in.m_terminalCode = 1; in.m_status = CLFViewBlockStatus::Ok;
        in.m_durationMs = 5000; in.m_tokens = 100;
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, makeSubagentNoticeBlock(in))));
        expect(s.blockCount() == 1_ul && s.revision() == 1_u64);
        const std::string id = s.blocks()[0].m_noticeId;
        expect(id == std::string("sub-xyz:1"));
        expect(s.blocks()[0].m_kind == CLFViewBlockKind::SubagentNotice);
        expect(s.blocks()[0].m_title == std::string("✓ 子任务结果 · review · 完成 · 5s · 100 tok"));
        // 同 task/终态 重试：耗时、tokens、正文变化均不得漂移 identity/重复/改终态。
        in.m_durationMs = 9999; in.m_tokens = 999; in.m_text = "changed retry text";
        expect(!s.apply(makeEvent(CLFViewEventKind::BlockClosed, makeSubagentNoticeBlock(in))));
        expect(s.blockCount() == 1_ul && s.revision() == 1_u64);
        expect(s.blocks()[0].m_title.find("5s") != std::string::npos);
        expect(s.blocks()[0].m_lines.size() == 1_ul && s.blocks()[0].m_lines[0].m_text == std::string("first body"));
        // 同 task 不同终态码 → 不同稳定身份，另一块（由 Manager 真实终态唯一性约束）。
        in.m_terminalCode = 2; in.m_status = CLFViewBlockStatus::Failed; in.m_text.clear(); in.m_diagnostic = "diag";
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, makeSubagentNoticeBlock(in))));
        expect(s.blockCount() == 2_ul && s.revision() == 2_u64);
        expect(s.blocks()[1].m_noticeId == std::string("sub-xyz:2"));
        expect(s.findBlock("notice", "sub-xyz:1") != nullptr);   // keyOf通知用(notice,noticeId)
        expect(s.findBlock("notice", "sub-xyz:2") != nullptr);
        // Store 既有普通块身份不受影响。
        CLFViewBlock ordinary = toolBlock("turn", "c", CLFViewBlockStatus::Ok, "✓ t");
        expect(s.apply(makeEvent(CLFViewEventKind::BlockClosed, ordinary)));
        expect(s.findBlock("turn", "tool:c") != nullptr);
    };
};

int main() {}
