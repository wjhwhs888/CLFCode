// qa_CLFActivityPanel.cpp — V2a Activity 面板排序/8行上限/溢出提示/净化行（UI-ACT-08 纯投影部分）
// 仅纯函数；未接 F2//tasks/活动条/真实 source，不把整条 UI-ACT-08 记 PASS。

#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFView/CLFActivityPanel.hpp"
#include "CLFView/CLFActivityText.hpp"

using namespace boost::ut;
using namespace CLF::CLFView;
using CLF::CLFTypes::CLFActivityItem;
using CLF::CLFTypes::CLFActivityKind;
using CLF::CLFTypes::CLFActivityStatus;

namespace {

CLFActivityItem mk(const std::string& id, const std::string& name,
                   CLFActivityStatus st, long long startedAt) {
    CLFActivityItem it;
    it.m_id = id;
    it.m_kind = CLFActivityKind::Subagent;
    it.m_name = name;
    it.m_status = st;
    it.m_startedAtMs = startedAt;
    return it;
}

std::vector<std::string> ids(const std::vector<CLFActivityItem>& v) {
    std::vector<std::string> out;
    for (const auto& it : v) out.push_back(it.m_id);
    return out;
}

} // anonymous namespace

const boost::ut::suite<"CLFActivityPanel"> tests = [] {
    "ACT-08 排序：Running 优先，再 startedAt 升序；未知 startedAt 排后；同值 stable 保原序；不改输入"_test = [] {
        const std::vector<CLFActivityItem> items{
            mk("A", "Alpha", CLFActivityStatus::Running, 300),
            mk("B", "Bravo", CLFActivityStatus::Running, 100),
            mk("C", "Charlie", CLFActivityStatus::Queued, 50),
            mk("D", "Delta", CLFActivityStatus::Finishing, 200),
            mk("E", "Echo", CLFActivityStatus::Running, 100),
            mk("F", "Foxtrot", CLFActivityStatus::Running, -1),
            mk("G", "Golf", CLFActivityStatus::Queued, 100)};
        const auto ordered = orderActivityItems(items);
        const std::vector<std::string> expectIds{"B", "E", "A", "F", "C", "G", "D"};
        expect(ids(ordered) == expectIds);
        // 纯函数：输入顺序/内容不变
        expect(items[0].m_id == std::string("A"));
        expect(items[3].m_id == std::string("D"));
        expect(items.size() == 7_ul);
        // 同值 B/E 均 Running start100：B 在 E 前（原序）；非 Running 也按 start 升序
        expect(ordered[0].m_id == std::string("B"));
        expect(ordered[1].m_id == std::string("E"));
    };

    "ACT-08 默认最多8行：10 active → 前8行 + 精确溢出「… 另有 2 项（/tasks）」总计数不丢"_test = [] {
        std::vector<CLFActivityItem> items;
        // 全部 Running，start 升序故意打乱；名称含正常 ASCII
        for (int i = 0; i < 10; ++i) {
            items.push_back(mk("id-" + std::to_string(i), "job-" + std::to_string(i),
                               CLFActivityStatus::Running, 1000 + (10 - i) * 100));
        }
        const auto panel = buildActivityPanel(items, 3000);
        expect(panel.m_totalActive == 10_ul);
        expect(panel.m_hiddenCount == 2_ul);
        expect(panel.m_lines.size() == 9_ul);
        expect(panel.m_lines.back() == std::string("… 另有 2 项（/tasks）"));
        // start 最小的 id-9 在最前，随后 id-8；第8行是 id-2；id-1/id-0 被折叠在溢出计数中
        expect(panel.m_lines[0].rfind("job-9 · ", 0) == 0);
        expect(panel.m_lines[1].rfind("job-8 · ", 0) == 0);
        expect(panel.m_lines[7].rfind("job-2 · ", 0) == 0);
        for (std::size_t i = 0; i < 8; ++i) {
            expect(panel.m_lines[i].find("运行中 · 1s") != std::string::npos);
        }
        expect(panel.m_lines[8].find("job-9") == std::string::npos);   // 溢出行只是计数提示，不是第9条任务
    };

    "ACT-08 窄窗/maxRows 参数：3→3+溢出7；0→仅溢出；≥总数→不溢出；空→空lines+空态常量"_test = [] {
        std::vector<CLFActivityItem> items;
        for (int i = 0; i < 10; ++i) {
            items.push_back(mk("id-" + std::to_string(i), "name-" + std::to_string(i),
                               CLFActivityStatus::Running, 100 + i));
        }
        const auto three = buildActivityPanel(items, 5000, 3);
        expect(three.m_totalActive == 10_ul && three.m_hiddenCount == 7_ul);
        expect(three.m_lines.size() == 4_ul);
        expect(three.m_lines.back() == std::string("… 另有 7 项（/tasks）"));
        expect(three.m_lines[0].rfind("name-0 · ", 0) == 0);

        const auto zero = buildActivityPanel(items, 5000, 0);
        expect(zero.m_totalActive == 10_ul && zero.m_hiddenCount == 10_ul);
        expect(zero.m_lines.size() == 1_ul);
        expect(zero.m_lines[0] == std::string("… 另有 10 项（/tasks）"));

        const auto all = buildActivityPanel(items, 5000, 10);
        expect(all.m_hiddenCount == 0_ul && all.m_lines.size() == 10_ul);
        expect(all.m_lines.back().rfind("name-9 · ", 0) == 0);   // 最后一行是真任务不是溢出

        const auto empty = buildActivityPanel({}, 5000);
        expect(empty.m_totalActive == 0_ul && empty.m_hiddenCount == 0_ul);
        expect(empty.m_lines.empty());
        expect(std::string(kActivityEmptyText) == std::string("没有正在运行的任务"));
    };

    "ACT-08 行净化：name 控制/双向/中文→? ASCII≤40；空 name 回退 id/任务；状态混合行走冻结词表"_test = [] {
        std::vector<CLFActivityItem> items;
        items.push_back(mk("c1", std::string("\x1B[31m") + "\xE2\x80\xAE" + "中文",
                           CLFActivityStatus::Running, 1000));
        items.push_back(mk("id-fallback", "", CLFActivityStatus::Queued, 2000));
        items.push_back(mk("", "", CLFActivityStatus::Finishing, 3000));
        const auto panel = buildActivityPanel(items, 5000);
        expect(panel.m_totalActive == 3_ul && panel.m_hiddenCount == 0_ul);
        expect(panel.m_lines.size() == 3_ul);
        // Running 优先：第一条是 c1；name 的 ESC/双向/中文不得泄露到行中
        const std::string& first = panel.m_lines[0];
        expect(first.find('\x1B') == std::string::npos);
        expect(first.find("\xE2\x80\xAE") == std::string::npos);
        expect(first.find("中文") == std::string::npos);
        expect(first.find("?[31m??") == 0_ul);
        expect(first.find(" · 运行中 · 4s") != std::string::npos);
        // 其余按 startedAt：Queued 2000 → id-fallback；Finishing 3000 空名回退「任务」
        expect(panel.m_lines[1].rfind("id-fallback · 排队中 · 3s", 0) == 0);
        expect(panel.m_lines[2].rfind("任务 · 收尾中 · 2s", 0) == 0);
    };
};

int main() {}
