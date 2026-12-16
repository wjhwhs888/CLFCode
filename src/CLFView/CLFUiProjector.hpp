// CLFUiProjector.hpp — 视图投影器骨架（设计-UI界面信息显示优化 v1.2 §2.1）
//
// 归口：clf_view 静态库（只依赖 clf_types，不依赖 core/TUI/FTXUI）。
// V0 只冻结合同版本与单调视图 revision 的生成；领域事件 → CLFViewEvent 的
// 具体投影（工具卡/助手流式/Diff/通知/瞬态状态槽）在 V1 按冻结契约补齐，
// 不在 V0 伪造未实现的行为。TUI 的 CLFViewStore 在 V1 消费这些事件。

#pragma once

#include <cstdint>

#include "CLFView/CLFViewTypes.hpp"

namespace CLF::CLFView {

class CLFUiProjector {
public:
    CLFUiProjector() = default;

    // reset：重新开始一次视图流（/clear、resume 新历史）；revision 从 0 重新计。
    void reset() noexcept { m_revision = 0; }

    int protocolVersion() const noexcept { return kClfViewProtocolVersion; }
    std::uint64_t revision() const noexcept { return m_revision; }

    // 生成下一条视图事件的单调 revision（从 1 开始）。
    std::uint64_t nextRevision() noexcept { return ++m_revision; }

private:
    std::uint64_t m_revision = 0;
};

} // namespace CLF::CLFView
