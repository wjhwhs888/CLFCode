// CLFActivityPanel.hpp — Activity 面板/列表的确定性投影（设计 v1.2 §13.5；测试 UI-ACT-08 纯投影部分）
//
// F2 与 /tasks 共用同一 active 投影（调用方只传 active-only 快照 items）：
//   - 排序：Running 优先；同组按 startedAtMs 升序（未知 -1 排已知之后）；同值 stable 保原序
//   - 最多显示 maxRows 行（默认 8），每行 "<净化的 name 或 id> · <冻结状态/耗时等>"
//   - 超出：精确一行 "… 另有 N 项（/tasks）"，总计数不丢
//   - 空：lines 为空，调用方显示 kActivityEmptyText（"没有正在运行的任务"）
// 纯函数、无时钟/I/O；nowMs 由调用方注入。F2 开关/活动条/真实 Hub 接线尚未实现。
//
// example:
//   auto panel = buildActivityPanel(hub.currentItems(), clock.steadyNowMs());
//   for (auto& line : panel.m_lines) draw(line);

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "CLFTypes/CLFActivity.hpp"

namespace CLF::CLFView {

inline constexpr const char* kActivityEmptyText = "没有正在运行的任务";
inline constexpr std::size_t kActivityPanelDefaultRows = 8;

struct CLFActivityPanel {
    std::size_t m_totalActive = 0;      // 输入 active 项总数（不因显示上限丢失）
    std::size_t m_hiddenCount = 0;      // 超出 maxRows 未逐行显示的项数
    std::vector<std::string> m_lines;   // 显示的项行，末尾可能附一条精确溢出提示；空=无 active
};

// 返回稳定排序后的副本（不改输入）：Running 优先，再 startedAt 升序（未知值排后）。
std::vector<CLF::CLFTypes::CLFActivityItem> orderActivityItems(
    const std::vector<CLF::CLFTypes::CLFActivityItem>& items);

// 输入应是 Hub 当前 active-only 项；nowMs 为同一单调毫秒。绝不造总数/百分比/ETA。
CLFActivityPanel buildActivityPanel(
    const std::vector<CLF::CLFTypes::CLFActivityItem>& items,
    long long nowMs,
    std::size_t maxRows = kActivityPanelDefaultRows);

} // namespace CLF::CLFView
