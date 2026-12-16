// CLFUiConfig.hpp — UI 显示配置（设计-UI界面信息显示优化 v1.2 §6.2 / §13.7）
//
// 纯数据类型，位于 clf_types 层：clf_view 的策略函数与 clf_core 的配置加载器
// 共用同一结构；不依赖 FTXUI、不进入模型请求或会话 JSONL。
//
// 只影响显示：
//   render_mode: auto（交互 TTY→rich，否则 plain）| rich | plain | legacy
//   color:       auto（TTY 且无 NO_COLOR）| always | never
//   activity_bar / verbose: 见设计 §13.7
//
// example:
//   CLF::CLFCore::CLFUiConfig ui;                 // 默认 auto/auto/true/false
//   const auto r = CLF::CLFView::resolveUi(input); // clf_view/CLFUiPolicy

#pragma once

#include <cstdint>

namespace CLF::CLFCore {

enum class CLFUiRenderMode : std::uint8_t {
    Auto = 0,
    Rich = 1,
    Plain = 2,
    Legacy = 3
};

enum class CLFUiColorMode : std::uint8_t {
    Auto = 0,
    Always = 1,
    Never = 2
};

struct CLFUiConfig {
    CLFUiRenderMode m_renderMode = CLFUiRenderMode::Auto;
    CLFUiColorMode  m_color = CLFUiColorMode::Auto;
    bool m_activityBar = true;
    bool m_verbose = false;

    // 解析诊断（只由 CLFConfigLoader 写；用于启动后 logger 恰一次 warn）：
    // 非法字符串枚举回退到 Auto，类型不符则按既有 loader 规则静默忽略。
    bool m_renderModeInvalid = false;
    bool m_colorInvalid = false;
};

} // namespace CLF::CLFCore
