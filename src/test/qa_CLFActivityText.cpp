// qa_CLFActivityText.cpp — V2a Activity 展示冻结词表/短标签/时间/tokens 纯函数（UI-PRG-01/02 部分）
// 仅纯格式化层；未接活动 UI 渲染，不把整条 UI-PRG 或真实 source 记 PASS。

#include <boost/ut.hpp>

#include <string>
#include <vector>

#include "CLFView/CLFActivityText.hpp"

using namespace boost::ut;
using namespace CLF::CLFView;
using CLF::CLFTypes::CLFActivityItem;
using CLF::CLFTypes::CLFActivityKind;
using CLF::CLFTypes::CLFActivityPhase;
using CLF::CLFTypes::CLFActivityProgress;
using CLF::CLFTypes::CLFActivityStatus;

namespace {

CLFActivityItem makeItem(const std::string& id, CLFActivityKind kind, CLFActivityStatus status) {
    CLFActivityItem it;
    it.m_id = id;
    it.m_kind = kind;
    it.m_name = "name-" + id;
    it.m_status = status;
    it.m_startedAtMs = 1000;
    return it;
}

bool allAsciiPrintable(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

} // anonymous namespace

const boost::ut::suite<"CLFActivityText"> tests = [] {
    "PRG-01 状态冻结词表：Queued→排队中 / Running→运行中 / Finishing→收尾中"_test = [] {
        expect(std::string(activityStatusLabel(CLFActivityStatus::Queued)) == "排队中");
        expect(std::string(activityStatusLabel(CLFActivityStatus::Running)) == "运行中");
        expect(std::string(activityStatusLabel(CLFActivityStatus::Finishing)) == "收尾中");
    };

    "PRG-01 phase 闭合枚举：Unknown/空省略；Starting/WaitingModel/Finalizing/ExecutingTool 冻结词表"_test = [] {
        CLFActivityProgress p;
        expect(formatActivityPhaseLabel(p).empty());   // Unknown
        p.m_phase = CLFActivityPhase::Starting;
        expect(formatActivityPhaseLabel(p) == std::string("启动中"));
        p.m_phase = CLFActivityPhase::WaitingModel;
        expect(formatActivityPhaseLabel(p) == std::string("等待模型"));
        p.m_phase = CLFActivityPhase::Finalizing;
        expect(formatActivityPhaseLabel(p) == std::string("收尾中"));
        p.m_phase = CLFActivityPhase::ExecutingTool;
        p.m_currentStep = "read_file";
        expect(formatActivityPhaseLabel(p) == std::string("执行工具 read_file"));
        p.m_currentStep = "";
        expect(formatActivityPhaseLabel(p) == std::string("执行工具"));
        // ExecutingTool step 中的控制/双向/中文被净化成 ASCII 短标签，无原文泄露
        p.m_currentStep = std::string("\x1B[31m") + "\xE2\x80\xAE" + "中文";
        const std::string label = formatActivityPhaseLabel(p);
        expect(label.rfind("执行工具 ", 0) == 0);
        const std::string stepPart = label.substr(std::string("执行工具 ").size());
        expect(allAsciiPrintable(stepPart));   // 只有 step 短标签要求 ASCII；phase 词表是中文
        expect(stepPart.size() <= 40_ul);
        expect(stepPart.find('\x1B') == std::string::npos);
        expect(stepPart.find("\xE2\x80\xAE") == std::string::npos);
    };

    "PRG-01 短标签净化：ASCII可打印保留/空白折叠/中文·控制·双向→?/41与4000字符截断≤40带..."_test = [] {
        expect(normalizeActivityShortLabel("read_file tool") == std::string("read_file tool"));
        expect(normalizeActivityShortLabel("  a\t\nb  ") == std::string("a b"));
        expect(normalizeActivityShortLabel("中文") == std::string("??"));
        expect(normalizeActivityShortLabel("\xE2\x80\xAE") == std::string("?"));
        expect(normalizeActivityShortLabel("\x1B[31m") == std::string("?[31m"));
        expect(allAsciiPrintable(normalizeActivityShortLabel("\x1B[31m")));

        const std::string a41(41, 'a');
        const std::string t41 = normalizeActivityShortLabel(a41, 40);
        expect(t41.size() == 40_ul);
        expect(t41 == std::string(37, 'a') + "...");

        std::string zh4000;
        for (int i = 0; i < 4000; ++i) zh4000 += "中";
        const std::string t4000 = normalizeActivityShortLabel(zh4000, 40);
        expect(t4000.size() <= 40_ul);
        expect(allAsciiPrintable(t4000));
        expect(t4000.size() >= 3_ul && t4000.substr(t4000.size() - 3) == "...");
        expect(t4000.find("中") == std::string::npos);

        expect(normalizeActivityShortLabel("abcdef", 3) == std::string("abc"));  // 无空间放 ... 纯截断
        expect(normalizeActivityShortLabel("abcdef", 0).empty());
        expect(normalizeActivityShortLabel("abc", 40) == std::string("abc"));
    };

    "PRG-01 iteration 1-based 仅≥1；步数仅 total>0 且 0<=completed<=total；非法全省略"_test = [] {
        CLFActivityProgress p;
        expect(formatActivityIteration(p).empty());
        p.m_iteration = 0;
        expect(formatActivityIteration(p).empty());
        p.m_iteration = 1;
        expect(formatActivityIteration(p) == std::string("第 1 轮"));
        p.m_iteration = 12;
        expect(formatActivityIteration(p) == std::string("第 12 轮"));

        p.m_totalSteps = 3; p.m_completedSteps = 0;
        expect(formatActivitySteps(p) == std::string("0/3 步"));
        p.m_completedSteps = 3;
        expect(formatActivitySteps(p) == std::string("3/3 步"));
        p.m_completedSteps = 4;   // >total
        expect(formatActivitySteps(p).empty());
        p.m_completedSteps = -1;
        expect(formatActivitySteps(p).empty());
        p.m_totalSteps = 0; p.m_completedSteps = 0;   // total 不大于0
        expect(formatActivitySteps(p).empty());
        p.m_totalSteps = -1; p.m_completedSteps = 0;
        expect(formatActivitySteps(p).empty());
    };

    "PRG-01 tokens：-1省略；0/999整数；1200→≈1.2k、9999→≈9.9k 十进制截断一位k"_test = [] {
        expect(formatActivityTokens(-1).empty());
        expect(formatActivityTokens(0) == std::string("≈0 tok"));
        expect(formatActivityTokens(999) == std::string("≈999 tok"));
        expect(formatActivityTokens(1000) == std::string("≈1.0k tok"));
        expect(formatActivityTokens(1200) == std::string("≈1.2k tok"));
        expect(formatActivityTokens(1299) == std::string("≈1.2k tok"));   // 截断不四舍五入
        expect(formatActivityTokens(9999) == std::string("≈9.9k tok"));
        expect(formatActivityTokens(10000) == std::string("≈10.0k tok"));
    };

    "PRG-02 elapsed clamp≥0/向前准确；age 仅 last∈[start,now] 才显示，未来/早于start/负值省略"_test = [] {
        expect(formatActivityElapsed(1000, 1000) == std::string("0s"));
        expect(formatActivityElapsed(2500, 1000) == std::string("1s"));
        expect(formatActivityElapsed(500, 1000) == std::string("0s"));    // start在未来→clamp0
        expect(formatActivityElapsed(5000, -1).empty());
        expect(formatActivityElapsed(-1, 1000).empty());

        expect(formatActivityAge(5000, 1000, 3000) == std::string("最近活动 2s 前"));
        expect(formatActivityAge(7000, 1000, 3000) == std::string("最近活动 4s 前"));   // 随钟增
        expect(formatActivityAge(5000, 1000, 1000) == std::string("最近活动 4s 前"));   // last==start 有效
        expect(formatActivityAge(5000, 1000, 5000) == std::string("最近活动 0s 前"));   // last==now 有效
        expect(formatActivityAge(5000, 1000, 5001).empty());   // 未来
        expect(formatActivityAge(5000, 1000, 999).empty());    // 早于start
        expect(formatActivityAge(5000, 1000, -1).empty());
        expect(formatActivityAge(5000, -1, 3000).empty());
        expect(activityAgeMs(5000, 1000, 1001).has_value());
        expect(activityAgeMs(5000, 1000, 1001).value() == 3999);
        expect(!activityAgeMs(5000, 1000, 900).has_value());
        expect(!activityAgeMs(5000, 1000, 9999).has_value());
    };

    "ACT-07 摘要只按 active 分桶：子代理 N · 后台任务 M；全空→空串"_test = [] {
        expect(formatActivitySummary({}).empty());
        std::vector<CLFActivityItem> items{
            makeItem("s1", CLFActivityKind::Subagent, CLFActivityStatus::Running),
            makeItem("s2", CLFActivityKind::Subagent, CLFActivityStatus::Queued),
            makeItem("j1", CLFActivityKind::BackgroundJob, CLFActivityStatus::Finishing)};
        expect(formatActivitySummary(items) == std::string("子代理 2 · 后台任务 1"));
        expect(formatActivitySummary({items[2]}) == std::string("后台任务 1"));
        expect(formatActivitySummary({items[0]}) == std::string("子代理 1"));
        // 计数准确随快照项减少：1 子代理/0 后台 → 只显示非零桶
        expect(formatActivitySummary({items[0], items[1]}) == std::string("子代理 2"));
    };

    "ACT-06/PRG-01/02 展示行：状态·耗时必在，phase/轮次/合法步数/tokens/最近活动按可得追加，未知省略且无百分比"_test = [] {
        CLFActivityItem it = makeItem("s1", CLFActivityKind::Subagent, CLFActivityStatus::Running);
        it.m_startedAtMs = 1000;
        CLFActivityProgress p;
        p.m_phase = CLFActivityPhase::ExecutingTool;
        p.m_currentStep = "read_file";
        p.m_iteration = 2;
        p.m_completedSteps = 1;
        p.m_totalSteps = 3;
        p.m_tokens = 1200;
        p.m_lastActivityAtMs = 4500;
        it.m_progress = p;
        const std::string line = formatActivityLine(it, 6000);
        expect(line == std::string("运行中 · 5s · 执行工具 read_file · 第 2 轮 · 1/3 步 · ≈1.2k tok · 最近活动 1s 前"));
        expect(line.find('%') == std::string::npos);
        expect(line.find("ETA") == std::string::npos);
        expect(line.find("百分比") == std::string::npos);

        CLFActivityItem bare = makeItem("s2", CLFActivityKind::Subagent, CLFActivityStatus::Running);
        bare.m_startedAtMs = 1000;
        expect(formatActivityLine(bare, 500) == std::string("运行中 · 0s"));   // start未来→0s，无progress

        CLFActivityProgress invalid;   // 全未知/非法
        invalid.m_phase = CLFActivityPhase::Unknown;
        invalid.m_iteration = 0;
        invalid.m_completedSteps = 9;
        invalid.m_totalSteps = 3;
        invalid.m_tokens = -1;
        invalid.m_lastActivityAtMs = 99999;   // 未来→省略
        bare.m_progress = invalid;
        expect(formatActivityLine(bare, 6000) == std::string("运行中 · 5s"));

        CLFActivityItem finishing = makeItem("s3", CLFActivityKind::BackgroundJob, CLFActivityStatus::Finishing);
        finishing.m_startedAtMs = -1;   // 耗时未知→省略
        expect(formatActivityLine(finishing, 6000) == std::string("收尾中"));
    };
};

int main() {}
