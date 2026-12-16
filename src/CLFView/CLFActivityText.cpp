// CLFActivityText.cpp — Activity 冻结展示词表/标签/计数纯函数实现

#include "CLFView/CLFActivityText.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "CLFTypes/CLFEncoding.hpp"

namespace CLF::CLFView {

using CLF::CLFTypes::CLFActivityItem;
using CLF::CLFTypes::CLFActivityKind;
using CLF::CLFTypes::CLFActivityPhase;
using CLF::CLFTypes::CLFActivityProgress;
using CLF::CLFTypes::CLFActivityStatus;

namespace {

struct Utf8Cp { std::uint32_t cp; std::size_t len; };

Utf8Cp decodeCp(const std::string& s, std::size_t pos) {
    const unsigned char c0 = static_cast<unsigned char>(s[pos]);
    if (c0 < 0x80) return {c0, 1};
    if ((c0 & 0xE0) == 0xC0 && pos + 1 < s.size())
        return {((c0 & 0x1Fu) << 6) | (static_cast<unsigned char>(s[pos + 1]) & 0x3Fu), 2};
    if ((c0 & 0xF0) == 0xE0 && pos + 2 < s.size())
        return {((c0 & 0x0Fu) << 12)
                    | ((static_cast<unsigned char>(s[pos + 1]) & 0x3Fu) << 6)
                    | (static_cast<unsigned char>(s[pos + 2]) & 0x3Fu), 3};
    if ((c0 & 0xF8) == 0xF0 && pos + 3 < s.size())
        return {((c0 & 0x07u) << 18)
                    | ((static_cast<unsigned char>(s[pos + 1]) & 0x3Fu) << 12)
                    | ((static_cast<unsigned char>(s[pos + 2]) & 0x3Fu) << 6)
                    | (static_cast<unsigned char>(s[pos + 3]) & 0x3Fu), 4};
    return {0xFFFDu, 1};
}

} // namespace

const char* activityStatusLabel(CLFActivityStatus status) {
    switch (status) {
        case CLFActivityStatus::Queued:    return "排队中";
        case CLFActivityStatus::Running:   return "运行中";
        case CLFActivityStatus::Finishing: return "收尾中";
    }
    return "运行中";
}

std::string normalizeActivityShortLabel(const std::string& raw, int maxChars) {
    if (maxChars <= 0) return std::string();
    // 先修正非法 UTF-8；再逐码点只保留 ASCII 可打印，其它（控制/双向/非ASCII）→'?'。
    const std::string valid = CLF::CLFCore::CLFEncoding::sanitizeUtf8(raw);
    std::string out;
    out.reserve(std::min<std::size_t>(valid.size(), static_cast<std::size_t>(maxChars) * 4u));
    for (std::size_t i = 0; i < valid.size();) {
        const Utf8Cp d = decodeCp(valid, i);
        i += d.len;
        const std::uint32_t cp = d.cp;
        if (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n') {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
        } else if (cp >= 0x20u && cp <= 0x7Eu) {
            out.push_back(static_cast<char>(cp));
        } else {
            out.push_back('?');
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() <= static_cast<std::size_t>(maxChars)) return out;
    const std::size_t limit = static_cast<std::size_t>(maxChars);
    if (limit <= 3) return out.substr(0, limit);   // 无空间放省略号：纯 ASCII 截断
    return out.substr(0, limit - 3) + "...";       // 全 ASCII → 字符数=字节数
}

std::string formatActivityPhaseLabel(const CLFActivityProgress& progress) {
    switch (progress.m_phase) {
        case CLFActivityPhase::Unknown:      return std::string();
        case CLFActivityPhase::Starting:     return "启动中";
        case CLFActivityPhase::WaitingModel: return "等待模型";
        case CLFActivityPhase::Finalizing:   return "收尾中";
        case CLFActivityPhase::ExecutingTool: {
            const std::string step = normalizeActivityShortLabel(progress.m_currentStep, 40);
            return step.empty() ? std::string("执行工具") : (std::string("执行工具 ") + step);
        }
    }
    return std::string();
}

std::string formatActivityIteration(const CLFActivityProgress& progress) {
    if (progress.m_iteration < 1) return std::string();
    return "第 " + std::to_string(progress.m_iteration) + " 轮";
}

std::string formatActivitySteps(const CLFActivityProgress& progress) {
    if (progress.m_totalSteps <= 0) return std::string();
    if (progress.m_completedSteps < 0) return std::string();
    if (progress.m_completedSteps > progress.m_totalSteps) return std::string();
    return std::to_string(progress.m_completedSteps) + "/"
         + std::to_string(progress.m_totalSteps) + " 步";
}

std::string formatActivityTokens(long long tokens) {
    if (tokens < 0) return std::string();
    if (tokens < 1000) return "≈" + std::to_string(tokens) + " tok";
    // 十进制截断一位 k（不是四舍五入）：1200→1.2k，9999→9.9k。
    const long long whole = tokens / 1000;
    const long long tenth = (tokens % 1000) / 100;
    return "≈" + std::to_string(whole) + "." + std::to_string(tenth) + "k tok";
}

std::string formatActivityElapsed(long long nowMs, long long startedAtMs) {
    if (startedAtMs < 0 || nowMs < 0) return std::string();
    const long long delta = nowMs > startedAtMs ? nowMs - startedAtMs : 0;   // start 在未来→0s
    return std::to_string(delta / 1000) + "s";
}

std::optional<long long> activityAgeMs(long long nowMs, long long startedAtMs,
                                       long long lastActivityAtMs) {
    if (nowMs < 0 || startedAtMs < 0 || lastActivityAtMs < 0) return std::nullopt;
    if (lastActivityAtMs < startedAtMs || lastActivityAtMs > nowMs) return std::nullopt;
    return nowMs - lastActivityAtMs;
}

std::string formatActivityAge(long long nowMs, long long startedAtMs,
                              long long lastActivityAtMs) {
    const auto age = activityAgeMs(nowMs, startedAtMs, lastActivityAtMs);
    if (!age) return std::string();
    return "最近活动 " + std::to_string(*age / 1000) + "s 前";
}

std::string formatActivitySummary(const std::vector<CLFActivityItem>& items) {
    std::size_t subagents = 0;
    std::size_t jobs = 0;
    for (const auto& it : items) {
        if (it.m_kind == CLFActivityKind::Subagent) ++subagents;
        else if (it.m_kind == CLFActivityKind::BackgroundJob) ++jobs;
    }
    std::string out;
    if (subagents > 0) out += "子代理 " + std::to_string(subagents);
    if (jobs > 0) {
        if (!out.empty()) out += " · ";
        out += "后台任务 " + std::to_string(jobs);
    }
    return out;
}

std::string formatActivityLine(const CLFActivityItem& item, long long nowMs) {
    std::string out = activityStatusLabel(item.m_status);
    const std::string elapsed = formatActivityElapsed(nowMs, item.m_startedAtMs);
    if (!elapsed.empty()) out += " · " + elapsed;
    if (item.m_progress) {
        const CLFActivityProgress& pr = *item.m_progress;
        const std::string phase = formatActivityPhaseLabel(pr);
        if (!phase.empty()) out += " · " + phase;
        const std::string iteration = formatActivityIteration(pr);
        if (!iteration.empty()) out += " · " + iteration;
        const std::string steps = formatActivitySteps(pr);
        if (!steps.empty()) out += " · " + steps;
        const std::string tokens = formatActivityTokens(pr.m_tokens);
        if (!tokens.empty()) out += " · " + tokens;
        const std::string age = formatActivityAge(nowMs, item.m_startedAtMs, pr.m_lastActivityAtMs);
        if (!age.empty()) out += " · " + age;
    }
    return out;
}

} // namespace CLF::CLFView
