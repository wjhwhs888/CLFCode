// qa_CLFViewContract.cpp — CLFViewContract v1 纯类型/阈值/投影骨架基础测试
// 对应 UI 线 V0：协议版本、纯数据默认值、CLFUiLimits 冻结阈值、projector revision。
// 注：这里只验证 V0 合同骨架；V1 的投影/渲染 oracle（VIEW/ID/DIF/DET 等）另补。

#include <boost/ut.hpp>

#include <cstdint>
#include <string>
#include <type_traits>

#include "CLFView/CLFUiProjector.hpp"
#include "CLFView/CLFViewTypes.hpp"

using namespace boost::ut;
using namespace CLF::CLFView;

const boost::ut::suite<"CLFViewContract"> tests = [] {
    "V0 协议版本：常量与事件默认携带 v1"_test = [] {
        expect(kClfViewProtocolVersion == 1);
        CLFViewEvent ev;
        expect(ev.m_protocolVersion == 1);
        expect(ev.m_revision == 0_u64);
        expect(ev.m_kind == CLFViewEventKind::BlockOpened);
        expect(ev.m_tone == CLFViewTone::Normal);
        expect(ev.m_text.empty());
        expect(ev.m_block.m_blockId.empty());
    };

    "V0 块默认值：纯数据安全缺省（原文按数据净化）"_test = [] {
        CLFViewBlock b;
        expect(b.m_kind == CLFViewBlockKind::Assistant);
        expect(b.m_status == CLFViewBlockStatus::Streaming);
        expect(b.m_blockId.empty());
        expect(b.m_turnId.empty());
        expect(b.m_callId.empty());
        expect(b.m_taskId.empty());
        expect(b.m_title.empty());
        expect(b.m_subtitle.empty());
        expect(b.m_lines.empty());
        expect(!b.m_collapsible);
        expect(b.m_defaultExpanded);
        expect(b.m_previewLines == 0);
        expect(b.m_copyText.empty());
        expect(!b.m_trusted);
        expect(b.m_sanitizeAsData);
        expect(b.m_attachments.empty());
    };

    "V0 数据行/附件：tone 默认与 CLFImageRef 四持久字段"_test = [] {
        CLFViewLine line;
        line.m_text = "hello";
        expect(line.m_tone == CLFViewTone::Normal);

        CLFViewAttachment a;
        expect(a.m_path.empty());
        expect(a.m_mimeType.empty());
        expect(a.m_sizeBytes == 0_u64);
        expect(a.m_source.empty());
        a.m_path = "pic.png";
        a.m_mimeType = "image/png";
        a.m_sizeBytes = 1234;
        a.m_source = "tool:read_file";
        expect(a.m_path == std::string("pic.png"));
        expect(a.m_sizeBytes == 1234_u64);

        // 合同为可平凡复制的纯数据（无回调/指针成员）。
        static_assert(std::is_copy_constructible_v<CLFViewBlock>);
        static_assert(std::is_copy_assignable_v<CLFViewEvent>);
    };

    "V0 块种类/状态枚举：覆盖首期身份与终态"_test = [] {
        expect(static_cast<int>(CLFViewBlockKind::User) == 0);
        expect(static_cast<int>(CLFViewBlockKind::BackgroundJobNotice)
               > static_cast<int>(CLFViewBlockKind::SubagentNotice));
        expect(static_cast<int>(CLFViewBlockStatus::Streaming) == 0);
        expect(CLFViewBlockStatus::Ok != CLFViewBlockStatus::Failed);
        expect(CLFViewBlockStatus::Cancelled != CLFViewBlockStatus::Uncertain);
        expect(CLFViewBlockStatus::Interrupted != CLFViewBlockStatus::Notice);
        expect(CLFViewTone::Added != CLFViewTone::Removed);
    };

    "V0 CLFUiLimits 冻结阈值：§3.3/§13.2/§13.5 数值逐项"_test = [] {
        static_assert(CLFUiLimits::kCompactCommandInlineLines == 2);
        static_assert(CLFUiLimits::kCompactCommandPreviewLines == 8);
        static_assert(CLFUiLimits::kFailurePreviewLines == 3);
        static_assert(CLFUiLimits::kDiffFullMaxChanged == 24);
        static_assert(CLFUiLimits::kDiffHeadChanged == 12);
        static_assert(CLFUiLimits::kDiffTailChanged == 6);
        static_assert(CLFUiLimits::kDiffCompactMaxChanged == 60);
        static_assert(CLFUiLimits::kDetailMaxBytesPerBlock == 256u * 1024u);
        static_assert(CLFUiLimits::kDetailMaxBytesPerStore == 8u * 1024u * 1024u);
        static_assert(CLFUiLimits::kActivityPanelMaxRows == 8);
        static_assert(CLFUiLimits::kActivitySnapshotMaxItems == 50);
        static_assert(CLFUiLimits::kShortLabelMaxChars == 40);
        // C=25 → 12+6=18 个已渲染改动行，折叠提示 F=7（§13.2）。
        expect(CLFUiLimits::kDiffHeadChanged + CLFUiLimits::kDiffTailChanged == 18);
        expect(CLFUiLimits::kDiffFullMaxChanged - 18 == 6);
        expect(CLFUiLimits::kDetailMaxBytesPerBlock * 32u
               == CLFUiLimits::kDetailMaxBytesPerStore);
    };

    "V0 CLFUiProjector 骨架：协议版本、单调 revision 与 reset"_test = [] {
        CLFUiProjector p;
        expect(p.protocolVersion() == kClfViewProtocolVersion);
        expect(p.revision() == 0_u64);
        expect(p.nextRevision() == 1_u64);
        expect(p.nextRevision() == 2_u64);
        expect(p.revision() == 2_u64);
        p.reset();
        expect(p.revision() == 0_u64);
        expect(p.nextRevision() == 1_u64);

        CLFUiProjector other;
        expect(other.revision() == 0_u64);
        expect(p.revision() == 1_u64);   // 实例独立
    };
};

int main() {}
