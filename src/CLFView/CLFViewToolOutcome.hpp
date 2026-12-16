// CLFViewToolOutcome.hpp — 工具 outcome 的显示映射（设计 v1.2 §13.1）
//
// 纯映射：后端 CLFToolOutcome → 视图块终态 / 符号 / ASCII 兜底文字。
// 不读取退出码/工具名推断 outcome（白名单 exit1 正常结果由后端标 Success）。
//
// example:
//   auto st = CLF::CLFView::viewStatusForToolOutcome(CLFToolOutcome::Partial);
//   const char* s = CLF::CLFView::toolOutcomeGlyph(CLFToolOutcome::Partial); // "◐"

#pragma once

#include "CLFTypes/CLFToolFacts.hpp"
#include "CLFView/CLFViewTypes.hpp"

namespace CLF::CLFView {

inline CLFViewBlockStatus viewStatusForToolOutcome(CLF::CLFTypes::CLFToolOutcome outcome) {
    using CLF::CLFTypes::CLFToolOutcome;
    switch (outcome) {
        case CLFToolOutcome::Success:              return CLFViewBlockStatus::Ok;
        case CLFToolOutcome::Failure:              return CLFViewBlockStatus::Failed;
        case CLFToolOutcome::Cancelled:            return CLFViewBlockStatus::Cancelled;
        case CLFToolOutcome::Uncertain:            return CLFViewBlockStatus::Uncertain;
        case CLFToolOutcome::DispatchedUnverified: return CLFViewBlockStatus::DispatchedUnverified;
        case CLFToolOutcome::Partial:              return CLFViewBlockStatus::Partial;
    }
    return CLFViewBlockStatus::Uncertain;
}

// 通常符号：Success ✓；Failure ✗；Cancelled ⏹；Uncertain ?；
// DispatchedUnverified ↗；Partial ◐（均非 ✓）。
inline const char* toolOutcomeGlyph(CLF::CLFTypes::CLFToolOutcome outcome) {
    using CLF::CLFTypes::CLFToolOutcome;
    switch (outcome) {
        case CLFToolOutcome::Success:              return "✓";
        case CLFToolOutcome::Failure:              return "✗";
        case CLFToolOutcome::Cancelled:            return "⏹";
        case CLFToolOutcome::Uncertain:            return "?";
        case CLFToolOutcome::DispatchedUnverified: return "↗";
        case CLFToolOutcome::Partial:              return "◐";
    }
    return "?";
}

// 无色/ASCII 兜底逐字文案（不只靠 glyph）。
inline const char* toolOutcomeAsciiLabel(CLF::CLFTypes::CLFToolOutcome outcome) {
    using CLF::CLFTypes::CLFToolOutcome;
    switch (outcome) {
        case CLFToolOutcome::Success:              return "[OK]";
        case CLFToolOutcome::Failure:              return "[FAIL]";
        case CLFToolOutcome::Cancelled:            return "[STOP]";
        case CLFToolOutcome::Uncertain:            return "?";
        case CLFToolOutcome::DispatchedUnverified: return "[sent-unverified]";
        case CLFToolOutcome::Partial:              return "[partial]";
    }
    return "?";
}

} // namespace CLF::CLFView
