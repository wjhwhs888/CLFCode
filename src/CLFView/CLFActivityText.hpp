// CLFActivityText.hpp — Activity 冻结展示词表/标签/计数（设计 v1.2 §13.5）
//
// 纯函数（clf_view，只依赖 clf_types）；不读时钟/环境、不 I/O。调用方传入
// 同一单调毫秒 nowMs（来自注入 ICLFClock::steadyNowMs）。绝不输出百分比/ETA/编造步数。
//
// 冻结词表：
//   Status: Queued→排队中, Running→运行中, Finishing→收尾中
//   Phase : Starting→启动中, WaitingModel→等待模型,
//           ExecutingTool→执行工具 <currentStep>, Finalizing→收尾中, Unknown/空→省略
//   iteration: 1-based 当前轮，仅 >=1 → "第 N 轮"
//   steps : 仅 total>0 && 0<=completed<=total → "N/M 步"
//   tokens: -1 省略；<1000→"≈N tok"；否则十进制截断一位 k →"≈X.Yk tok"
//   elapsed: max(0, now-startedAtMs) 向下取整秒 → "Ns"；start 未知→省略
//   age   : 仅 lastActivityAtMs ∈ [startedAtMs, nowMs] 才显示 → "最近活动 Ns 前"
//   摘要   : 仅 active 分桶非零项 "子代理 N · 后台任务 M"；全空→空串（隐藏）
//
// example:
//   auto label = normalizeActivityShortLabel(raw, 40); // ASCII≤40, 截断带 "..."
//   auto tok = formatActivityTokens(1200);             // "≈1.2k tok"
//   auto elapsed = formatActivityElapsed(nowMs, item.m_startedAtMs);

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "CLFTypes/CLFActivity.hpp"

namespace CLF::CLFView {

const char* activityStatusLabel(CLF::CLFTypes::CLFActivityStatus status);

// 净化短标签：ASCII 可打印 0x20–0x7E 保留；空白折叠为单空格并 trim；控制/双向/
// 非 ASCII 原文每个码点→'?'；结果 ASCII ≤maxChars，超长以 ASCII "..." 截断。
std::string normalizeActivityShortLabel(const std::string& raw, int maxChars = 40);

// 空/Unknown → ""；ExecutingTool 的 step 清理后为空则只给 "执行工具"。
std::string formatActivityPhaseLabel(const CLF::CLFTypes::CLFActivityProgress& progress);
std::string formatActivityIteration(const CLF::CLFTypes::CLFActivityProgress& progress);
std::string formatActivitySteps(const CLF::CLFTypes::CLFActivityProgress& progress);
std::string formatActivityTokens(long long tokens);
std::string formatActivityElapsed(long long nowMs, long long startedAtMs);

// 仅当 now/start/last 有效且 last∈[start,now] 返回非负 age 毫秒；否则 nullopt。
std::optional<long long> activityAgeMs(long long nowMs, long long startedAtMs,
                                       long long lastActivityAtMs);
std::string formatActivityAge(long long nowMs, long long startedAtMs,
                              long long lastActivityAtMs);   // "" or "最近活动 Ns 前"

// 摘要条：仅 active 分桶计数（items 已是 active-only 快照）；全空返回 ""。
std::string formatActivitySummary(const std::vector<CLF::CLFTypes::CLFActivityItem>& items);

// "运行中 · 2s" 起，按可得字段依次追加 phase/轮次/步数/tok/最近活动；未知一律省略。
std::string formatActivityLine(const CLF::CLFTypes::CLFActivityItem& item, long long nowMs);

} // namespace CLF::CLFView
