// CLFUiPolicy.hpp — UI 启动显示策略（设计-UI界面信息显示优化 v1.2 §13.7）
//
// 纯函数：输入配置 + CLI 覆盖 + 是否非交互 + TTY 探测结果 + NO_COLOR 状态，
// 输出有效 render_mode、是否启用颜色、待 logger 输出的 warning 文案。
// 不做 I/O、不读环境变量、不写日志——便于确定性单测；main 负责取值和 logger。
//
// 真值表（§13.7）：
//   render_mode:
//     非交互(--prompt/--prompt-file/管道) → plain（恒，不进入 rich/legacy）
//     --plain（CLI）                       → plain（最高，覆盖配置）
//     auto  : stdin+stdout 均交互 TTY → rich；否则 → plain
//     rich  : 交互 TTY → rich；否则 → plain + warn 一次
//     plain : plain
//     legacy: legacy（内部/显式兼容的既有 FTXUI 路径）
//   color:
//     --no-color / never → 无色（最高）
//     非空 NO_COLOR      → 无色（always 也抑制；空串不抑制）
//     auto               → 仅 stdout 为 TTY 时启用
//     always             → 允许非 TTY 启用
//     非交互             → 恒无色（--prompt/管道只输出最终回答文本）
//
// example:
//   CLFUiResolveInput in; in.m_config = config.m_ui;
//   in.m_stdinTty = CLFPlatform::stdinIsTty(); ...
//   const auto r = CLF::CLFView::resolveUi(in);

#pragma once

#include <string>
#include <vector>

#include "CLFTypes/CLFUiConfig.hpp"

namespace CLF::CLFView {

struct CLFUiResolveInput {
    CLF::CLFCore::CLFUiConfig m_config;
    bool m_cliPlain = false;        // --plain
    bool m_cliNoColor = false;      // --no-color
    bool m_nonInteractive = false;  // --prompt / --prompt-file（只输出最终回答）
    bool m_stdinTty = false;
    bool m_stdoutTty = false;
    bool m_noColorEnv = false;      // NO_COLOR 非空 => true（空串 => false）
};

struct CLFUiResolution {
    CLF::CLFCore::CLFUiRenderMode m_renderMode = CLF::CLFCore::CLFUiRenderMode::Plain;
    bool m_colorEnabled = false;
    std::vector<std::string> m_warnings;   // 每条恰一次；main 在 logger 初始化后输出
};

// 纯策略入口（不抛异常；不依赖当前终端或环境）。
CLFUiResolution resolveUi(const CLFUiResolveInput& input);

// NO_COLOR 规范：存在且非空才抑制颜色；空串不抑制。
bool hasNonEmptyNoColorEnv(const char* value);

// 诊断/日志用名称。
const char* uiRenderModeName(CLF::CLFCore::CLFUiRenderMode mode);
const char* uiColorModeName(CLF::CLFCore::CLFUiColorMode mode);

} // namespace CLF::CLFView
