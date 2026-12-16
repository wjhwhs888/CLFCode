// CLFConfirmBar.cpp — 确认栏组件渲染实现

#include "CLFTUI/CLFConfirmBar.hpp"
#include "CLFTUI/CLFTerminal.hpp"

namespace CLF::CLFTUI {

CLFConfirmBar::PromptParts CLFConfirmBar::splitPrompt(const std::string& prompt) {
    size_t nl = prompt.find('\n');
    if (nl == std::string::npos)
        return {prompt, ""};
    return {prompt.substr(0, nl), prompt.substr(nl + 1)};
}

ftxui::Element CLFConfirmBar::render(const CLFTerminal::ContentSnapshot& snap) const {
    if (!snap.confirmActive)
        return ftxui::emptyElement();

    using namespace ftxui;

    ftxui::Elements body;
    if (snap.confirmIsQuestion) {
        body.push_back(ftxui::hbox({
            ftxui::text("  ？ 模型提问") | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
            snap.confirmHeader.empty() ? ftxui::text("") : ftxui::text(" — " + snap.confirmHeader) | ftxui::bold,
        }));
        body.push_back(ftxui::paragraph("    " + snap.confirmPrompt));
        if (snap.confirmQuestionTyping) {
            body.push_back(ftxui::hbox({
                ftxui::text("    ✎ "),
                ftxui::text(snap.confirmTypingBuffer + "▌") | ftxui::bold,
            }));
            body.push_back(ftxui::dim(ftxui::text(
                snap.confirmQuestionMulti ? "    Enter 提交回答  Esc 返回选项  Backspace 删除" :
                                            "    Enter 提交回答  Esc 取消/返回  Backspace 删除")));
        } else {
            for (size_t i = 0; i < snap.confirmOpts.size(); ++i) {
                const bool sel = (static_cast<int>(i) == snap.confirmSel);
                const bool freeItem = snap.confirmOpts[i] == "Chat about this…";
                std::string marker;
                if (freeItem) marker = "✎ ";
                else if (snap.confirmQuestionMulti) {
                    const bool checked = i < snap.confirmChecked.size() && snap.confirmChecked[i];
                    marker = checked ? "[✓] " : "[ ] ";
                } else marker = sel ? "● " : "○ ";
                auto label = ftxui::text((sel ? "  › " : "    ") + marker + snap.confirmOpts[i]);
                if (sel) label = label | ftxui::bold | ftxui::color(ftxui::Color::Green);
                Elements row{label};
                if (i < snap.confirmDescriptions.size() && !snap.confirmDescriptions[i].empty())
                    row.push_back(ftxui::text("  " + snap.confirmDescriptions[i]) | ftxui::dim);
                body.push_back(ftxui::hbox(std::move(row)));
            }
            if (!snap.confirmHint.empty())
                body.push_back(ftxui::text("    " + snap.confirmHint) | ftxui::color(ftxui::Color::Orange1));
            body.push_back(ftxui::dim(ftxui::text(
                snap.confirmQuestionMulti ? "    ↑↓ 选择  Space 勾选/取消  Enter 提交  Esc 取消" :
                                            "    ↑↓ 选择  Enter 提交  Esc 取消")));
        }
    } else {
        auto parts = splitPrompt(snap.confirmPrompt);
        body.push_back(ftxui::hbox({
            ftxui::text("  ⚠ "),
            ftxui::text(parts.headline) | ftxui::bold | ftxui::color(ftxui::Color::Orange1),
        }));
        if (!parts.detail.empty())
            body.push_back(ftxui::dim(ftxui::paragraph("    " + parts.detail)));
        for (size_t i = 0; i < snap.confirmOpts.size(); ++i) {
            const bool sel = (static_cast<int>(i) == snap.confirmSel);
            auto marker = sel ? ftxui::text("● ") | ftxui::bold | ftxui::color(ftxui::Color::Green)
                              : ftxui::text("○ ") | ftxui::dim;
            auto label = ftxui::text(snap.confirmOpts[i]);
            if (sel) label = label | ftxui::bold;
            body.push_back(ftxui::hbox({ftxui::text(sel ? "  › " : "    "), marker, label}));
        }
        body.push_back(ftxui::dim(ftxui::text("    ← → / ↑ ↓ 选择  Enter 确认  Esc 中断  F12 取消")));
    }

    ftxui::Elements all;
    all.push_back(ftxui::separator());
    all.insert(all.end(), body.begin(), body.end());
    return ftxui::vbox(std::move(all));
}


} // namespace CLF::CLFTUI
