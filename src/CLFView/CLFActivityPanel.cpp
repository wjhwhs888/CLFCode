// CLFActivityPanel.cpp — Activity 面板排序/行投影纯函数实现（§13.5/UI-ACT-08）

#include "CLFView/CLFActivityPanel.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "CLFView/CLFActivityText.hpp"

namespace CLF::CLFView {

using CLF::CLFTypes::CLFActivityItem;
using CLF::CLFTypes::CLFActivityStatus;

std::vector<CLFActivityItem> orderActivityItems(const std::vector<CLFActivityItem>& items) {
    std::vector<CLFActivityItem> ordered = items;
    auto runningRank = [](const CLFActivityItem& it) -> int {
        return it.m_status == CLFActivityStatus::Running ? 0 : 1;
    };
    auto startKey = [](const CLFActivityItem& it) -> long long {
        return it.m_startedAtMs >= 0 ? it.m_startedAtMs : -1;
    };
    std::stable_sort(ordered.begin(), ordered.end(),
        [&](const CLFActivityItem& a, const CLFActivityItem& b) {
            const int ra = runningRank(a);
            const int rb = runningRank(b);
            if (ra != rb) return ra < rb;   // Running 优先
            const long long ka = startKey(a);
            const long long kb = startKey(b);
            const bool ua = ka < 0;
            const bool ub = kb < 0;
            if (ua != ub) return !ua;       // 未知 start 排已知之后
            if (!ua && ka != kb) return ka < kb;   // startedAt 升序
            return false;                   // 同值保持原稳定顺序
        });
    return ordered;
}

CLFActivityPanel buildActivityPanel(const std::vector<CLFActivityItem>& items,
                                    long long nowMs, std::size_t maxRows) {
    CLFActivityPanel panel;
    panel.m_totalActive = items.size();
    const auto ordered = orderActivityItems(items);
    const std::size_t shown = std::min(maxRows, ordered.size());
    panel.m_hiddenCount = ordered.size() - shown;
    panel.m_lines.reserve(shown + (panel.m_hiddenCount > 0 ? 1u : 0u));
    for (std::size_t i = 0; i < shown; ++i) {
        const auto& it = ordered[i];
        std::string name = normalizeActivityShortLabel(it.m_name, 40);
        if (name.empty()) name = normalizeActivityShortLabel(it.m_id, 40);
        if (name.empty()) name = "任务";
        panel.m_lines.push_back(name + " · " + formatActivityLine(it, nowMs));
    }
    if (panel.m_hiddenCount > 0) {
        panel.m_lines.push_back("… 另有 " + std::to_string(panel.m_hiddenCount) + " 项（/tasks）");
    }
    return panel;
}

} // namespace CLF::CLFView
