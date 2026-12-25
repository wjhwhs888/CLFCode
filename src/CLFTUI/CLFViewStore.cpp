// CLFViewStore.cpp — 视图块存储实现（设计 v1.2 §13.3/§13.4）

#include "CLFTUI/CLFViewStore.hpp"

#include "CLFTypes/CLFTextUtil.hpp"
#include "CLFView/CLFViewText.hpp"

namespace CLF::CLFTUI {

using namespace CLF::CLFView;

namespace {

bool isTerminalStatus(CLFViewBlockStatus status) {
    switch (status) {
        case CLFViewBlockStatus::Ok:
        case CLFViewBlockStatus::Failed:
        case CLFViewBlockStatus::Cancelled:
        case CLFViewBlockStatus::Uncertain:
        case CLFViewBlockStatus::Interrupted:
        case CLFViewBlockStatus::Notice:
        case CLFViewBlockStatus::DispatchedUnverified:
        case CLFViewBlockStatus::Partial:
            return true;
        case CLFViewBlockStatus::Streaming:
        case CLFViewBlockStatus::Running:
            return false;
    }
    return true;
}

bool sameLine(const CLFViewLine& a, const CLFViewLine& b) {
    return a.m_text == b.m_text && a.m_tone == b.m_tone;
}

bool sameAttachment(const CLFViewAttachment& a, const CLFViewAttachment& b) {
    return a.m_path == b.m_path && a.m_mimeType == b.m_mimeType
        && a.m_sizeBytes == b.m_sizeBytes && a.m_source == b.m_source;
}

bool sameBlock(const CLFViewBlock& a, const CLFViewBlock& b) {
    if (a.m_blockId != b.m_blockId || a.m_turnId != b.m_turnId
        || a.m_noticeId != b.m_noticeId
        || a.m_callId != b.m_callId || a.m_taskId != b.m_taskId
        || a.m_kind != b.m_kind || a.m_status != b.m_status
        || a.m_title != b.m_title || a.m_subtitle != b.m_subtitle
        || a.m_actionText != b.m_actionText
        || a.m_summaryHiddenLines != b.m_summaryHiddenLines
        || a.m_collapsible != b.m_collapsible
        || a.m_defaultExpanded != b.m_defaultExpanded
        || a.m_compactHidden != b.m_compactHidden
        || a.m_compactDetailVisible != b.m_compactDetailVisible
        || a.m_compactDiffFolded != b.m_compactDiffFolded
        || a.m_previewLines != b.m_previewLines
        || a.m_copyText != b.m_copyText
        || a.m_inputText != b.m_inputText
        || a.m_trusted != b.m_trusted
        || a.m_sanitizeAsData != b.m_sanitizeAsData
        || a.m_detailTruncated != b.m_detailTruncated
        || a.m_detailTruncateReason != b.m_detailTruncateReason
        || a.m_lines.size() != b.m_lines.size()
        || a.m_detailLines.size() != b.m_detailLines.size()
        || a.m_attachments.size() != b.m_attachments.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.m_lines.size(); ++i) {
        if (!sameLine(a.m_lines[i], b.m_lines[i])) return false;
    }
    for (std::size_t i = 0; i < a.m_detailLines.size(); ++i) {
        if (!sameLine(a.m_detailLines[i], b.m_detailLines[i])) return false;
    }
    for (std::size_t i = 0; i < a.m_attachments.size(); ++i) {
        if (!sameAttachment(a.m_attachments[i], b.m_attachments[i])) return false;
    }
    return true;
}

} // namespace

CLFViewStore::Key CLFViewStore::keyOf(const CLFViewBlock& block) {
    // 类型化通知的稳定身份只用后端给定 m_noticeId（taskId:终态码）；同任务
    // 同终态重复提交命中同键被终态冻结幂等忽略，不随耗时/文案变化漂移。
    if (!block.m_noticeId.empty()) return Key("notice", block.m_noticeId);
    return Key(block.m_turnId, block.m_blockId);
}

void CLFViewStore::clearTransient() noexcept {
    m_transientStatus.clear();
    m_transientTone = CLFViewTone::Normal;
}

void CLFViewStore::reset() {
    m_blocks.clear();
    m_index.clear();
    m_rawAssistantText.clear();
    m_revision = 0;
    clearTransient();
}

const CLFViewBlock* CLFViewStore::findBlock(const std::string& turnId,
                                            const std::string& blockId) const noexcept {
    auto it = m_index.find(Key(turnId, blockId));
    if (it == m_index.end()) return nullptr;
    return &m_blocks[it->second];
}

void CLFViewStore::enforceDetailBudget() {
    const std::size_t perBlock = CLFUiLimits::kDetailMaxBytesPerBlock;
    const std::size_t perStore = CLFUiLimits::kDetailMaxBytesPerStore;
    std::size_t total = 0;
    for (auto& b : m_blocks) {
        if (b.m_kind != CLFViewBlockKind::ToolInvocation) continue;
        if (b.m_copyText.size() > perBlock) {
            b.m_copyText = CLF::CLFCore::CLFTextUtil::utf8SafeHead(
                b.m_copyText, perBlock, "");
            b.m_detailTruncated = true;
            b.m_detailTruncateReason = "单块上限";
            b.m_detailLines.clear();   // 详情文本已被裁剪；结构化着色行不得越过预算
            b.m_compactDetailVisible = false;
            b.m_compactDiffFolded = false;
        }
        total += b.m_copyText.size();
    }
    if (total <= perStore) return;
    // 超全 store 上限：从最旧块开始丢 detail，直到回到预算内（保留摘要/块顺序）。
    for (auto& b : m_blocks) {
        if (total <= perStore) break;
        if (b.m_kind != CLFViewBlockKind::ToolInvocation || b.m_copyText.empty()) continue;
        total -= b.m_copyText.size();
        b.m_copyText.clear();
        b.m_detailLines.clear();
        b.m_compactDetailVisible = false;
        b.m_compactDiffFolded = false;
        b.m_detailTruncated = true;
        b.m_detailTruncateReason = "显示上限";
    }
}

bool CLFViewStore::insertNew(const CLFViewBlock& block) {
    if (block.m_blockId.empty()) return false;
    const Key key = keyOf(block);
    if (m_index.find(key) != m_index.end()) return false;
    m_index.emplace(key, m_blocks.size());
    m_blocks.push_back(block);
    enforceDetailBudget();
    ++m_revision;
    clearTransient();
    return true;
}

bool CLFViewStore::replaceActive(std::size_t index, const CLFViewBlock& incoming) {
    CLFViewBlock& current = m_blocks[index];
    if (isTerminalStatus(current.m_status)) return false;   // 首个终态后冻结
    if (sameBlock(current, incoming)) return false;         // 同态重复不改 revision
    current = incoming;
    if (isTerminalStatus(incoming.m_status)) {
        m_rawAssistantText.erase(keyOf(incoming));          // final 替换后丢弃 raw 累积
    }
    enforceDetailBudget();
    ++m_revision;
    clearTransient();
    return true;
}

bool CLFViewStore::applyAssistantDelta(const CLFViewEvent& ev) {
    CLFViewBlock incoming = ev.m_block;
    if (incoming.m_blockId.empty()) return false;
    if (incoming.m_kind != CLFViewBlockKind::Assistant) return false;

    auto it = m_index.find(keyOf(incoming));
    if (it == m_index.end()) {
        incoming.m_kind = CLFViewBlockKind::Assistant;
        incoming.m_status = CLFViewBlockStatus::Streaming;
        const std::string safe = CLFViewText::sanitizeUntrusted(ev.m_text);
        incoming.m_copyText = safe;
        incoming.m_lines.clear();
        if (!safe.empty()) {
            incoming.m_lines.push_back(CLFViewLine{safe, ev.m_tone});
        }
        if (insertNew(incoming)) {
            m_rawAssistantText[keyOf(incoming)] = ev.m_text;
            return true;
        }
        return false;
    }

    CLFViewBlock& current = m_blocks[it->second];
    // 流式增量只允许作用于同一 Assistant 流式块；终态/其他种类一律迟到忽略。
    if (current.m_kind != CLFViewBlockKind::Assistant) return false;
    if (isTerminalStatus(current.m_status)) return false;
    if (ev.m_text.empty()) return false;
    // raw 跨 delta 累积后再整体净化：跨分片的 UTF-8 码点/控制序列也能正确处理。
    std::string& raw = m_rawAssistantText[keyOf(current)];
    raw += ev.m_text;
    const std::string safe = CLFViewText::sanitizeUntrusted(raw);
    current.m_copyText = safe;
    current.m_lines.assign(1, CLFViewLine{safe, ev.m_tone});
    ++m_revision;
    clearTransient();
    return true;
}

bool CLFViewStore::applyFinalError(const CLFViewEvent& ev) {
    clearTransient();
    CLFViewBlock incoming = ev.m_block;
    incoming.m_kind = CLFViewBlockKind::Error;
    incoming.m_status = CLFViewBlockStatus::Failed;
    if (incoming.m_blockId.empty()) return false;

    auto it = m_index.find(keyOf(incoming));
    if (it == m_index.end()) return insertNew(incoming);
    // 同一 key 的最终失败只落一次；已有终态（含同态重复）不再改内容/顺序。
    if (isTerminalStatus(m_blocks[it->second].m_status)) return false;
    m_blocks[it->second] = incoming;
    ++m_revision;
    return true;
}

bool CLFViewStore::apply(const CLFViewEvent& ev) {
    switch (ev.m_kind) {
        case CLFViewEventKind::BlockOpened: {
            const CLFViewBlock& incoming = ev.m_block;
            if (incoming.m_blockId.empty()) return false;
            if (m_index.find(keyOf(incoming)) != m_index.end()) return false; // 重复 Started
            return insertNew(incoming);
        }
        case CLFViewEventKind::BlockUpdated: {
            const CLFViewBlock& incoming = ev.m_block;
            if (incoming.m_blockId.empty()) return false;
            auto it = m_index.find(keyOf(incoming));
            if (it == m_index.end()) return false;   // 不存在的 ID 不建幽灵块
            return replaceActive(it->second, incoming);
        }
        case CLFViewEventKind::BlockClosed: {
            const CLFViewBlock& incoming = ev.m_block;
            if (incoming.m_blockId.empty()) return false;
            auto it = m_index.find(keyOf(incoming));
            if (it == m_index.end()) return insertNew(incoming);  // Finished 无 Started
            return replaceActive(it->second, incoming);
        }
        case CLFViewEventKind::AssistantDelta:
            return applyAssistantDelta(ev);
        case CLFViewEventKind::TransientStatus:
            if (ev.m_text.empty()) {
                clearTransient();
            } else {
                m_transientStatus = ev.m_text;
                m_transientTone = ev.m_tone;
            }
            return false;   // 只进状态槽，不改块/内容 revision
        case CLFViewEventKind::FinalError:
            return applyFinalError(ev);
    }
    return false;
}

} // namespace CLF::CLFTUI
