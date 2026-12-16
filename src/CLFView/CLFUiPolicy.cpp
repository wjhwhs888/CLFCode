// CLFUiPolicy.cpp — UI 启动显示策略纯函数实现（设计 v1.2 §13.7）

#include "CLFView/CLFUiPolicy.hpp"

namespace CLF::CLFView {

using CLF::CLFCore::CLFUiColorMode;
using CLF::CLFCore::CLFUiConfig;
using CLF::CLFCore::CLFUiRenderMode;

namespace {

constexpr const char* kWarnRenderInvalid =
    "ConfigLoader: ui.render_mode is invalid; falling back to auto";
constexpr const char* kWarnColorInvalid =
    "ConfigLoader: ui.color is invalid; falling back to auto";
constexpr const char* kWarnRichWithoutTty =
    "ConfigLoader: ui.render_mode=rich requires an interactive TTY; falling back to plain";

} // namespace

bool hasNonEmptyNoColorEnv(const char* value) {
    return value != nullptr && value[0] != '\0';
}

const char* uiRenderModeName(CLFUiRenderMode mode) {
    switch (mode) {
        case CLFUiRenderMode::Auto:   return "auto";
        case CLFUiRenderMode::Rich:   return "rich";
        case CLFUiRenderMode::Plain:  return "plain";
        case CLFUiRenderMode::Legacy: return "legacy";
    }
    return "auto";
}

const char* uiColorModeName(CLFUiColorMode mode) {
    switch (mode) {
        case CLFUiColorMode::Auto:   return "auto";
        case CLFUiColorMode::Always: return "always";
        case CLFUiColorMode::Never:  return "never";
    }
    return "auto";
}

CLFUiResolution resolveUi(const CLFUiResolveInput& input) {
    CLFUiResolution out;
    const CLFUiConfig& cfg = input.m_config;

    if (cfg.m_renderModeInvalid) out.m_warnings.emplace_back(kWarnRenderInvalid);
    if (cfg.m_colorInvalid)      out.m_warnings.emplace_back(kWarnColorInvalid);

    const bool interactiveTty = input.m_stdinTty && input.m_stdoutTty;

    if (input.m_nonInteractive) {
        // --prompt/--prompt-file：只输出最终回答，不进入交互 TUI。
        out.m_renderMode = CLFUiRenderMode::Plain;
    } else if (input.m_cliPlain) {
        out.m_renderMode = CLFUiRenderMode::Plain;
    } else {
        switch (cfg.m_renderMode) {
            case CLFUiRenderMode::Auto:
                out.m_renderMode = interactiveTty ? CLFUiRenderMode::Rich
                                                  : CLFUiRenderMode::Plain;
                break;
            case CLFUiRenderMode::Rich:
                if (interactiveTty) {
                    out.m_renderMode = CLFUiRenderMode::Rich;
                } else {
                    out.m_renderMode = CLFUiRenderMode::Plain;
                    out.m_warnings.emplace_back(kWarnRichWithoutTty);
                }
                break;
            case CLFUiRenderMode::Plain:
                out.m_renderMode = CLFUiRenderMode::Plain;
                break;
            case CLFUiRenderMode::Legacy:
                out.m_renderMode = CLFUiRenderMode::Legacy;
                break;
        }
    }

    // 颜色：NO_COLOR 非空与 --no-color/never 永远抑制；非交互只输出纯文本。
    if (input.m_nonInteractive || input.m_cliNoColor || input.m_noColorEnv) {
        out.m_colorEnabled = false;
    } else {
        switch (cfg.m_color) {
            case CLFUiColorMode::Auto:
                out.m_colorEnabled = input.m_stdoutTty;
                break;
            case CLFUiColorMode::Always:
                out.m_colorEnabled = true;
                break;
            case CLFUiColorMode::Never:
                out.m_colorEnabled = false;
                break;
        }
    }

    return out;
}

} // namespace CLF::CLFView
