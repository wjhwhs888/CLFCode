// CLFViewStore.hpp — 视图块存储（设计-UI界面信息显示优化 v1.2 §2.1/§13.3/§13.4）
//
// 只管理类型化 CLFViewEvent/CLFViewBlock 的身份、顺序、终态冻结与内容 revision：
//   - 身份键 (turnId, blockId)；工具卡 "tool:"+callId，Assistant "assistant:"+turnId
//   - BlockOpened 建块；BlockUpdated 就地更新；BlockClosed 收敛终态；无 Started 的
//     Closed 直接建终态块
//   - 首个终态后冻结：迟到 Updated / 第二次 Closed（含相反终态）忽略；同态重复
//     不新块、不改顺序/内容/revision
//   - AssistantDelta 只追加同一流式块预览（raw 累积后经 CLFViewText 净化输出，
//     跨分片 UTF-8/控制序列不误伤）；最终 Closed 用完整 final 块替换（不追加
//     第二份）；重复/冲突 final 不覆盖已接受终态
//   - TransientStatus 只写独立单行瞬态槽，不建块、不改内容 revision；FinalError
//     清槽并仅落一个 Error/Failed 终态块；任何被接受的块内容变化清空瞬态槽
//   - 不解析工具 stdout、不读 Manager、不写会话/日志；纯内存、单线程（UI 泵线程）
//
// example:
//   CLF::CLFTUI::CLFViewStore store;
//   store.apply(openedEvent);   // true，revision 1
//   store.apply(closedEvent);   // true，同一块就地终态，revision 2
//   store.apply(closedEvent);   // false，幂等

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "CLFView/CLFViewTypes.hpp"

namespace CLF::CLFTUI {

class CLFViewStore {
public:
    CLFViewStore() = default;

    // 应用一条视图事件。返回 true 当且仅当块列表/内容或内容 revision 发生变化。
    // TransientStatus 只更新瞬态槽（不建块、不改 revision），返回 false。
    // 重复/迟到/无身份事件安全忽略，返回 false。
    bool apply(const CLF::CLFView::CLFViewEvent& ev);

    // 清空全部块、索引、内容 revision 与瞬态槽（/clear、新会话）。
    void reset();

    const std::vector<CLF::CLFView::CLFViewBlock>& blocks() const noexcept {
        return m_blocks;
    }
    std::size_t blockCount() const noexcept { return m_blocks.size(); }
    std::uint64_t revision() const noexcept { return m_revision; }

    // 按身份查块；不存在返回 nullptr（指针仅在下次 apply/reset 前有效）。
    const CLF::CLFView::CLFViewBlock* findBlock(const std::string& turnId,
                                                const std::string& blockId) const noexcept;

    // 独立瞬态状态槽（重试等待/可恢复错误）：不进入 blocks()，不影响 revision。
    const std::string& transientStatus() const noexcept { return m_transientStatus; }
    CLF::CLFView::CLFViewTone transientTone() const noexcept { return m_transientTone; }
    void clearTransient() noexcept;

private:
    using Key = std::pair<std::string, std::string>;
    static Key keyOf(const CLF::CLFView::CLFViewBlock& block);

    bool insertNew(const CLF::CLFView::CLFViewBlock& block);
    bool replaceActive(std::size_t index, const CLF::CLFView::CLFViewBlock& incoming);
    // §13.2/§13.7 详情保留预算：ToolInvocation 的 copyText 单块≤256KiB；
    // 全 store 合计≤8MiB，超限从最旧块开始丢弃 detail（保留摘要，标 truncated）。
    void enforceDetailBudget();
    bool applyAssistantDelta(const CLF::CLFView::CLFViewEvent& ev);
    bool applyFinalError(const CLF::CLFView::CLFViewEvent& ev);

    std::vector<CLF::CLFView::CLFViewBlock> m_blocks;
    std::map<Key, std::size_t> m_index;
    // Assistant 流式 raw 累积（跨 delta 的 UTF-8/控制序列保持完整后再净化）；
    // 对外 m_copyText/m_lines 始终是 CLFViewText 净化后的安全文本。
    std::map<Key, std::string> m_rawAssistantText;
    std::uint64_t m_revision = 0;
    std::string m_transientStatus;
    CLF::CLFView::CLFViewTone m_transientTone = CLF::CLFView::CLFViewTone::Normal;
};

} // namespace CLF::CLFTUI
