// CLFComputerUsePrompt.cpp — CUA 确认提示安全渲染实现

#include "CLFCore/CLFComputerUsePrompt.hpp"

#include <algorithm>
#include <string>

namespace CLF::CLFCore {
namespace {

std::string safeDisplayField(const std::string& input, std::size_t maxBytes) {
    std::string text = input;
    for (char& raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        if (c < 0x20u || c == 0x7Fu) raw = '?';
    }
    if (text.size() <= maxBytes) return text;
    std::size_t end = maxBytes;
    // 不截断在 UTF-8 续字节中间：向后扩到下一码点边界（仅用于展示，安全截断到 maxBytes+3）。
    while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0u) == 0x80u) ++end;
    return text.substr(0, end);
}

const char* actionPrompt(const std::string& action) {
    if (action == "screenshot") return "截取该窗口客户区截图";
    if (action == "click") return "在该窗口执行一次鼠标点击";
    if (action == "scroll") return "在该窗口执行一次滚轮滚动";
    if (action == "type_text") return "向该窗口输入文本";
    if (action == "press_key") return "向该窗口发送单个按键";
    return "对该窗口执行一次电脑操作";
}

} // namespace

std::string formatComputerUseConfirmPrompt(const CLFComputerUseConfirmRequest& request,
                                           bool allowSessionGrant) {
    const std::string title = safeDisplayField(request.m_title, 120);
    const std::string app = safeDisplayField(request.m_app, 80);
    std::string out;
    out += allowSessionGrant ? "● 电脑自动操作确认\n" : "● 电脑自动操作确认（仅本次）\n";
    out += "  ⎿ 动作: " + std::string(actionPrompt(request.m_action)) + "\n";
    out += "  ⎿ 窗口: " + (title.empty() ? std::string("(无标题)") : title) + "\n";
    out += "  ⎿ 应用: " + (app.empty() ? std::string("(未知)") : app) +
           "  PID " + std::to_string(request.m_pid) + "\n";
    if (allowSessionGrant) {
        out += "  ⎿ 选「确认，本会话此类不再询问」仅对本窗口本会话此类动作免人工确认；\n";
        out += "    其他动作/窗口仍确认；允许后本次观察立即失效，后续动作须重新截图。\n";
        out += "  ⎿ 拒绝/超时会拉黑该窗口 token，直到重新列出窗口。\n";
    } else {
        out += "  ⎿ 允许后本次观察立即失效，后续动作须重新截图并再次确认；\n";
        out += "    拒绝/超时会拉黑该窗口 token，直到重新列出窗口。\n";
    }
    return out;
}

} // namespace CLF::CLFCore
