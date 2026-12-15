// CLFTipsBar.cpp — Tips 行实现（A5，设计-工具调用循环上限机制改造 §3.4）

#include "CLFTUI/CLFTipsBar.hpp"

#include <filesystem>
#include <fstream>

#include <ftxui/dom/elements.hpp>

#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFTypes/CLFPeriodicTimer.hpp"
#include "CLFTypes/CLFEventBus.hpp"   // 分册 2 块 1：事件活动计数

namespace CLF::CLFTUI {
using namespace CLF::CLFCore;  // CLFConfigLoader / CLFLogger（CLFRepl.cpp 同模式）

namespace {

// 兜底条目（文件缺失/解析失败时）——constexpr const char* 数组：
// 文件级非平凡静态对象（vector/set）在 boost::ut 静态析构期跨 TU 析构
// 顺序未定义（本项目两次段错误教训），仅此形式安全
constexpr const char* const kDefaultTips[] = {
    "/help 帮助 · /context 上下文 · Shift+Tab 切换安全模式",
    "Ctrl+T 展开思考 · Ctrl+N 换行 · Ctrl+R 折叠 · Esc 中断",
    "复杂任务可分阶段完成，触顶后输入「继续」接着做",
    "长时间无响应可 Esc 中断，或输入「停止过度思考」",
    "高危操作会弹出确认，仔细核对后选择",
    "/vision 图片输入 · /computer 电脑自动操作（需视觉模型并启用配置）",
    "CUA 截图/动作逐次确认 · F12 取消不拉黑 · dispatched_unverified 须重新截图确认",
};

} // anonymous namespace

CLFTipsBar::CLFTipsBar(CLF::CLFTypes::ICLFProgressOutput* output,
                       int rotateIntervalSec,
                       int silenceThresholdSec,
                       std::string tipsPath,
                       bool startTimer,
                       CLF::CLFTypes::CLFEventBus* bus)
    : m_output(output)
    , m_entries(loadEntries(tipsPath))
    , m_rotateIntervalSec(rotateIntervalSec)
    , m_silenceThresholdSec(silenceThresholdSec)
    , m_bus(bus) {
    if (!m_bus && m_output) m_lastActivity = m_output->activityCount();
    if (m_bus) {
        // 分册 2 块 1（设计 4.2）：活动数据源切事件——ToolFinished（语义帧）
        // + ContentDelta（增量帧）双订阅；handler 只加原子计数（快操作）
        m_subSemanticId = m_bus->subscribe(
            [this](const CLF::CLFTypes::CLFAgentEvent&) {
                m_eventActivity.fetch_add(1);
            }, CLF::CLFTypes::ChannelPolicy::Lossless).m_id;
        m_subDeltaId = m_bus->subscribe(
            [this](const CLF::CLFTypes::CLFAgentEvent&) {
                m_eventActivity.fetch_add(1);
            }, CLF::CLFTypes::ChannelPolicy::Coalescing).m_id;
    }
    if (startTimer) {
        // 构造即启动（项目惯例）；析构自动 stop（CLFPeriodicTimer 析构即 stop）
        m_timer = std::make_unique<CLF::CLFTypes::CLFPeriodicTimer>(
            std::chrono::seconds(m_rotateIntervalSec),
            [this]() { tick(); });
    }
}

CLFTipsBar::~CLFTipsBar() {
    // 退订（分发线程 drain 完剩余事件后退出）
    if (m_bus) {
        if (m_subSemanticId >= 0) m_bus->unsubscribe(m_subSemanticId);
        if (m_subDeltaId >= 0) m_bus->unsubscribe(m_subDeltaId);
    }
    // m_timer 析构即 stop
}

std::vector<std::string> CLFTipsBar::loadEntries(const std::string& tipsPath) const {
    const std::string path = tipsPath.empty()
        ? CLFConfigLoader::resolvePath("config/tips.txt") : tipsPath;
    // u8path：中文路径按 ANSI 代码页窄构造会乱码（编码陷阱族）
    std::ifstream f(std::filesystem::u8path(path));
    std::vector<std::string> entries;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();  // CRLF
        if (line.empty() || line[0] == '#') continue;               // 空行/注释
        entries.push_back(line);
    }
    if (!entries.empty()) return entries;

    // 兜底：内置默认条目（保证 Tips 永远有内容）
    std::vector<std::string> fallback;
    for (const char* s : kDefaultTips) fallback.emplace_back(s);
    CLFLogger::instance().warn("[TipsBar] tips file missing/invalid, fallback defaults: " + path);
    return fallback;
}

void CLFTipsBar::tick() {
    if (!m_busy.load()) {
        // 回合外（用户闲置）：无"无响应"语义——静默清零。
        // 2026-10-12 实机取证：原实现无条件累积（回合结束后 timer 持续
        // tick、activityCount 不再增长），用户闲置 1 小时后新回合误报
        // "⚠ 已 3600s 无响应"——把用户闲置当成了 AI 无响应。
        m_silenceSec = 0;
        ++m_rotateIndex;
        return;
    }
    // 分册 2 块 1：活动数据源——有总线走事件计数（模型/工具活动），
    // 无总线兼容旧路径 activityCount
    const uint64_t now = m_bus ? m_eventActivity.load()
                               : (m_output ? m_output->activityCount() : 0);
    if (now != m_lastActivity.load()) {
        // 有输出活动 → 静默清零（异常消除回灰轮播）
        m_silenceSec = 0;
        m_lastActivity = now;
    } else {
        m_silenceSec += static_cast<uint64_t>(m_rotateIntervalSec);
    }
    ++m_rotateIndex;
}

std::string CLFTipsBar::currentLine(bool busy) const {
    if (!busy || m_entries.empty()) return std::string();
    const uint64_t silence = m_silenceSec.load();
    if (silence >= static_cast<uint64_t>(m_silenceThresholdSec)) {
        return "⚠ 已 " + std::to_string(silence) + "s 无响应，可 Esc 中断后输入「停止过度思考」继续";
    }
    // "Tips: " 前缀标识（2026-09-02 实机验收反馈）；异常态 ⚠ 已自带标识不加
    return "Tips: " + m_entries[m_rotateIndex.load() % m_entries.size()];
}

ftxui::Element CLFTipsBar::render(bool busy) const {
    setBusy(busy);   // 每帧更新快照供 tick 读取（回合边界判断）
    const std::string line = currentLine(busy);
    if (line.empty()) return ftxui::emptyElement();
    const bool isWarning = line.rfind("⚠", 0) == 0;
    return ftxui::text(line)
        | ftxui::color(isWarning ? ftxui::Color::RedLight : ftxui::Color::GrayDark);
}

} // namespace CLF::CLFTUI
