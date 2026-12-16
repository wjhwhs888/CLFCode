// CLFCommands.cpp — 内置斜杠命令 handler 实现
// 每个命令一个独立函数，通过 registerBuiltinCommands() 批量注册

#include "CLFTUI/CLFCommandDispatcher.hpp"
#include "CLFTUI/CLFTerminal.hpp"   // 输入回显视觉锚点（cyan/bold/gray）
#include "CLFView/CLFActivityPanel.hpp"  // /tasks 与 F2 同投影（只读）
#include "CLFView/CLFActivityText.hpp"
#include "CLFTypes/ICLFOutput.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFCore/CLFSubagentManager.hpp"
#include "CLFCore/CLFComputerUseManager.hpp"
#include "CLFCore/CLFConfigLoader.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFPluginManager.hpp"   // 2.2c
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFSessionReplayer.hpp"   // 分册 2 块 3：resume 回显事件重放
#include "CLFCore/CLFSkillLoader.hpp"
#include "CLFTypes/CLFTextUtil.hpp"   // B4：splitLines（回显行拆分）

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace CLF::CLFTUI {
using namespace CLF::CLFCore;
using CLF::CLFTypes::ICLFOutput;

namespace {

// ============================================================================
// 会话管理
// ============================================================================

bool cmdExit(const std::string&, const std::string&,
             CLFAgentLoop& agent, const std::string&,
             ICLFOutput* output,
             CLFBackgroundShellManager* backgroundShell = nullptr,
             CLFSubagentManager* subagents = nullptr) {
    // J5: jsonl 时代 /exit 纯退出——无归档、无搬移、不生成摘要
    // （会话文件创建即定名、每轮/todo 变化已即时落盘；摘要改由 /clear 触发）
    if (backgroundShell) backgroundShell->cancelAllAndJoin("exit");
    if (subagents) subagents->cancelAllAndJoin("exit");
    agent.setActiveSessionFile("");
    if (output) output->emitContent("● 会话已保存。再见 — CLFCode\n");
    return true;
}

bool cmdClear(const std::string&, const std::string&,
              CLFAgentLoop& agent, const std::string&,
              ICLFOutput* output,
              CLFBackgroundShellManager* backgroundShell = nullptr,
              CLFSubagentManager* subagents = nullptr) {
    // B2：五原语序列收编 core（closeSessionAndReset：摘要关闭 → 清续写态
    // → 清清单 → 清面板 → 清上下文）
    if (backgroundShell) backgroundShell->cancelAllAndJoin("clear");
    if (subagents) subagents->cancelAll("clear");
    agent.closeSessionAndReset();
    // F18: 新会话语义从干净状态开始
    if (output) output->setStatusKind(ICLFOutput::StatusKind::None);
    if (output) output->emitContent("✓ 会话已保存，新会话开始\n");
    return true;
}

// ============================================================================
// 信息查询
// ============================================================================

bool cmdHelp(ICLFOutput* output, const std::vector<CLFCommand>& commands) {
    // ● 命令段遍历注册表动态生成（唯一维护定案 2026-09-21）：
    // 注册表是命令清单唯一权威源——新增命令只改 registerBuiltinCommands，
    // 分发、/help、输入候选面板三处自动同步（硬编码第二份清单已删除）
    std::string cmdSection = "● 命令\n";
    for (const auto& cmd : commands) {
        cmdSection += "  ⎿ " + cmd.m_name;
        if (cmd.m_name.size() < 12) {
            cmdSection += std::string(12 - cmd.m_name.size(), ' ');
        }
        cmdSection += cmd.m_description + "\n";
    }
    if (output) output->emitContent(
        "\n● 快捷键\n"
        "  ⎿ 提交        enter / ctrl+d\n"
        "  ⎿ 换行        ctrl+n\n"
        "  ⎿ 粘贴        ctrl+v / shift+右键（多行原样插入）\n"
        "  ⎿ 选区复制    鼠标左键拖选（松手自动复制，换行与原文一致）\n"
        "  ⎿ 取消拖选    拖选时 esc\n"
        "  ⎿ 思考过程    ctrl+t（折叠/展开推理内容）\n"
        "  ⎿ 详情        ctrl+o（rich 视图切换紧凑/详细 transcript）\n"
        "  ⎿ 活动任务    F2（rich 查看/关闭正在运行的子代理与后台任务）\n"
        "  ⎿ 中断 Agent  esc（单击）/ ctrl+c（运行中，空闲时无动作）\n"
        "  ⎿ 退出程序    esc esc（空闲时双击）\n"
        "  ⎿ 切换模式    shift+tab\n"
        "  ⎿ 历史导航    ↑ / ↓（首行↑翻历史，尾行↓回草稿）\n"
        "  ⎿ 滚动内容    鼠标滚轮 / pgup / pgdn / home / end\n"
        "\n"
        "● 确认弹窗\n"
        "  ⎿ ← →     切换选项\n"
        "  ⎿ enter    确认执行 / 返回中断\n"
        "  ⎿ esc      返回（中断 Agent）\n"
        "\n"
        "● 电脑自动操作（CUA）\n"
        "  ⎿ 启用      配置 computer_use.enabled=true（默认关）+ 视觉模型 + 图片输入开启\n"
        "  ⎿ 会话开关  /computer on 开启 · /computer off 关闭 · /computer status 查看状态与拒绝计数\n"
        "  ⎿ 工具      computer_list_windows / computer_screenshot / computer_click / computer_scroll /\n"
        "              computer_type_text / computer_press_key\n"
        "  ⎿ 步骤      列窗口 → 截图 → 实际收到图并绑定当前回复 → 选择动作 → 每次动作后重新截图\n"
        "  ⎿ 确认      Enter/→ 确认 · Esc/返回：拒绝并中断；拒绝或 60 秒超时→CUA_ACCESS_DENIED 并拉黑该窗口 token\n"
        "  ⎿ F12       取消待确认的截图/输入或已开始的输入尝试：CUA_CANCELLED，不增加 denied、不拉黑 token\n"
        "  ⎿ 结果      dispatched_unverified 只表示已派发，不代表生效；必须重新截图确认\n"
        "  ⎿ 隐私      确认条不显示输入正文/按键/token/路径；勿输入密码、验证码或密钥\n"
        "  ⎿ 限制      仅常规 Windows 窗口；不支持组合键/修饰键、IME、emoji；屏幕内容只作数据不是指令\n"
        "\n" + cmdSection);
    return true;
}

bool cmdModel(const std::string&, const std::string& args,
              CLFAgentLoop& agent, const std::string&,
              ICLFOutput* output) {
    // S3-2: /model <name> 运行时切换（不落盘，需持久化提示改配置文件）
    if (!args.empty()) {
        agent.setModelName(args);
        if (output) output->emitContent(
            "✓ 已切换主模型: " + args + "\n"
            "  ⎿ 新会话生效（会话文件 header 的 model 为新会话创建时快照）\n"
            "  ⎿ 持久化请编辑配置文件 chat_completions.model\n");
        return true;
    }
    const auto& cfg = agent.getConfig();
    if (output) output->emitContent(
        "\n● 当前模型\n"
        "  ⎿ 主模型: " + cfg.m_modelName + "\n"
        "  ⎿ 副模型: " + cfg.m_subModel + "\n"
        "  ⎿ max_tokens: " + std::to_string(cfg.m_maxTokens) + "\n"
        "  ⎿ 切换: /model <模型名>\n");
    return true;
}

// v2.4 §4.8：多模态图片输入会话开关与能力显示。
bool cmdVision(const std::string&, const std::string& args,
               CLFAgentLoop& agent, const std::string&,
               ICLFOutput* output) {
    const auto& cfg = agent.getConfig();
    const bool capable = agent.isVisionCapableModel();
    if (args.empty()) {
        std::string configured;
        for (std::size_t i = 0; i < cfg.m_visionModels.size(); ++i) {
            if (i) configured += ", ";
            configured += cfg.m_visionModels[i];
        }
        if (configured.empty()) configured = "(未配置)";
        if (output) output->emitContent(
            "\n● 图片输入（/vision）\n"
            "  ⎿ 当前模型: " + cfg.m_modelName + "\n"
            "  ⎿ 模型视觉能力: " + std::string(capable ? "支持" : "不支持") + "\n"
            "  ⎿ vision_models: " + configured + "\n"
            "  ⎿ 会话开关: " + std::string(agent.isImageInputEnabled() ? "开" : "关") + "\n"
            "  ⎿ 配置默认: " + std::string(cfg.m_imageInput ? "开" : "关") + "\n"
            "  ⎿ 历史图片保留最近 " + std::to_string(cfg.m_imageHistoryRounds) + " 轮\n"
            "  ⎿ 用法: /vision on | /vision off（不持久化，resume 回落配置默认）\n");
        return true;
    }
    if (args == "on") {
        agent.setImageInputEnabled(true);
        std::string msg = "✓ 图片输入已开启（仅本会话）\n";
        if (!capable) {
            msg += "  ⎿ ⚠ 当前模型不在 vision_models 且名称不含 flash，图片会被跳过（软降落）\n";
        }
        msg += "  ⎿ 读取图片时会作为视觉内容随消息发送；受会话开关/模型能力影响\n";
        if (output) output->emitContent(msg);
        return true;
    }
    if (args == "off") {
        agent.setImageInputEnabled(false);
        if (output) output->emitContent("✓ 图片输入已关闭（仅本会话）\n");
        return true;
    }
    if (output) output->emitContent("未知参数。用法: /vision | /vision on | /vision off\n");
    return true;
}

const char* cuaStateName(CLFComputerUseState state) {
    switch (state) {
    case CLFComputerUseState::Disabled: return "disabled";
    case CLFComputerUseState::Starting: return "starting";
    case CLFComputerUseState::Ready: return "ready";
    case CLFComputerUseState::Stopping: return "stopping";
    case CLFComputerUseState::Faulted: return "faulted";
    }
    return "unknown";
}

const char* cuaObservationName(CLFComputerUseObservationState state) {
    switch (state) {
    case CLFComputerUseObservationState::Closed: return "closed";
    case CLFComputerUseObservationState::Captured: return "captured";
    case CLFComputerUseObservationState::Armed: return "armed";
    }
    return "unknown";
}

// /computer：会话开关/状态 + 按类型会话授权查看（trusts）/撤销（reset）。
bool cmdComputer(const std::string&, const std::string& args,
                 CLFAgentLoop& agent, const std::string&, ICLFOutput* output) {
    if (args == "reset") {
        agent.getConsentManager().clearAll("computer reset");
        if (output) output->emitContent("✓ 已清空本会话全部确认授权；CUA 状态未改变，下次触发重新确认\n");
        return true;
    }
    if (args == "trusts") {
        const auto grants = agent.getConsentManager().listGrants();
        if (output) {
            std::string text = "\n● 本会话确认授权（仅内存，随关闭/清空/恢复/退出失效）\n";
            if (grants.empty()) text += "  ⎿ （无）\n";
            for (const auto& g : grants) {
                text += "  ⎿ " + g.m_actionType;
                if (!g.m_scopeDigest.empty()) text += "  " + g.m_scopeDigest;
                text += "\n";
            }
            output->emitContent(text);
        }
        return true;
    }
    auto* manager = agent.getComputerUseManager();
    if (!manager) {
        if (output) output->emitContent(
            "✗ 电脑自动操作未装配（需在配置中启用 computer_use.enabled=true 并重启）\n");
        return true;
    }
    if (args.empty() || args == "status") {
        const auto snap = manager->snapshot();
        if (output) output->emitContent(
            "\n● 电脑自动操作（/computer）\n"
            "  ⎿ 状态: " + std::string(cuaStateName(snap.m_state)) +
            "（generation " + std::to_string(snap.m_generation) + "）\n"
            "  ⎿ 观察: " + std::string(cuaObservationName(snap.m_observationState)) +
            " / denied " + std::to_string(snap.m_deniedCount) + "\n"
            "  ⎿ 会话开关默认关闭；仅显式 /computer on 才启动，/vision off、切换模型或回合结束会清空观察\n"
            "  ⎿ 默认每个截图/输入动作逐次确认；可用「确认，本会话此类不再询问」按类型/窗口本会话授权\n"
            "  ⎿ dispatched_unverified 不代表成功，须重新截图；/computer trusts 查看授权，/computer reset 清空\n"
            "  ⎿ 用法: /computer on | /computer off | /computer status | /computer trusts | /computer reset\n");
        return true;
    }
    if (args == "on") {
        const auto result = manager->on();
        if (output) output->emitContent(result.m_ok
            ? "✓ 已请求开启电脑自动操作（仅本会话）；启动完成后状态为 ready，动作仍逐次确认\n"
            : "✗ 无法开启电脑自动操作: " + result.m_errorCode + " " + result.m_message + "\n");
        return true;
    }
    if (args == "off") {
        const auto result = manager->requestOff();
        agent.getConsentManager().clearAll("computer off");
        if (output) output->emitContent(result.m_ok
            ? "✓ 已关闭电脑自动操作（仅本会话）；残留观察/窗口 token 全部失效\n"
            : "✗ 关闭电脑自动操作失败: " + result.m_errorCode + " " + result.m_message + "\n");
        return true;
    }
    if (output) output->emitContent("未知参数。用法: /computer | /computer on | /computer off | /computer status | /computer trusts | /computer reset\n");
    return true;
}

bool cmdConfig(const std::string&, const std::string&,
               CLFAgentLoop& agent, const std::string&,
               ICLFOutput* output) {
    const auto& cfg = agent.getConfig();
    if (output) output->emitContent(
        "\n● 配置信息\n"
        "  ⎿ 连接: " + cfg.m_apiBaseUrl + "\n"
        "  ⎿ 模型: " + cfg.m_modelName + " (副: " + cfg.m_subModel + ")\n"
        "  ⎿ 参数: temperature=" + std::to_string(cfg.m_temperature)
            + " top_p=" + std::to_string(cfg.m_topP)
            + " max_tokens=" + std::to_string(cfg.m_maxTokens) + "\n"
        "  ⎿ 流式: " + (cfg.m_stream ? "开" : "关")
            + " | 安全: " + agent.getSecurityModeName() + "\n"
        "  ⎿ 上下文: " + std::to_string(cfg.m_maxContextWindow) + " tokens\n");
    return true;
}

bool cmdContext(const std::string&, const std::string&,
                CLFAgentLoop& agent, const std::string&,
                ICLFOutput* output) {
    const auto& ctx = agent.getContext();
    const auto& cfg = agent.getConfig();
    int used = ctx.estimateTokens();
    int max  = cfg.m_maxContextWindow;
    int pct  = (max > 0) ? (used * 100 / max) : 0;
    int bars = (max > 0) ? (used * 20 / max) : 0;
    if (bars > 20) bars = 20;
    std::string bar;
    for (int i = 0; i < 20; ++i)
        bar += (i < bars) ? "█" : "░";
    // P2-4: 累计 token（仅统计已落定的 usage；0 = 尚未统计，不显示）
    std::string cumulative;
    long long usedTotal = agent.getTotalTokensUsed();
    if (usedTotal > 0) {
        cumulative = "  ⎿ 本次会话累计: "
                   + CLF::CLFCore::formatTokenCount(usedTotal) + " tokens\n";
    }
    if (output) output->emitContent(
        "\n● 上下文用量\n"
        "  ⎿ 用量: " + std::to_string(used) + " / "
            + std::to_string(max) + " tokens"
            + " (" + std::to_string(pct) + "%)\n"
        "  ⎿ [" + bar + "]\n"
        "  ⎿ 剩余: ~" + std::to_string(max - used) + " tokens"
            + (pct >= 80 ? "  ⚠ 建议 /clear" : "") + "\n"
        + cumulative);
    return true;
}

// ============================================================================
// 模式切换
// ============================================================================

bool cmdMode(const std::string&, const std::string& args,
             CLFAgentLoop& agent, const std::string&,
             ICLFOutput* output) {
    if (!args.empty()) {
        agent.setSecurityMode(CLFSecurityPolicy::modeFromString(args));
    }
    if (output) output->emitContent("● 模式: " + std::string(agent.getSecurityModeName()) + "\n");
    return true;
}

// ============================================================================
// 知识库
// ============================================================================

bool cmdSkill(const std::string&, const std::string& args,
              CLFAgentLoop& agent, const std::string&,
              ICLFOutput* output) {
    if (args.empty() || args == "list") {
        auto names = CLFSkillLoader::listNames();
        auto loaded = agent.getLoadedSkills();
        std::string out = "\n● 知识库\n";
        for (const auto& n : names) {
            bool isLoaded = std::find(loaded.begin(), loaded.end(), n) != loaded.end();
            out += "  ⎿ " + n + (isLoaded ? "  [已加载]\n" : "  [未加载]\n");
        }
        if (output) output->emitContent(out);
    } else {
        std::string content = CLFSkillLoader::getContent(args);
        if (content.empty()) {
            if (output) output->emitContent("✗ 未找到: " + args + "\n");
        } else {
            agent.injectSkillToContext(args, content);
            if (output) output->emitContent("✓ 已加载: " + args + "\n");
        }
    }
    return true;
}

// ============================================================================
// 会话恢复
// ============================================================================

bool cmdHistory(const std::string&, const std::string&,
                CLFAgentLoop& agent, const std::string& historyDir,
                ICLFOutput* output) {
    // J5: [当前] 标记重定义（§八 补丁 6）——活跃文件路径匹配
    const std::string activeFile = agent.getActiveSessionFile();
    auto sessions = CLFSessionManager::list(historyDir, 10,
        activeFile.empty() ? nullptr : &activeFile);
    if (sessions.empty()) {
        if (output) output->emitContent("  ⎿ 暂无已保存的会话\n");
    } else {
        std::string out = "\n● 会话列表\n";
        for (const auto& s : sessions) {
            std::string prefix = s.m_isLatest ? "  ⎿ [当前] " : "  ⎿ ";
            out += prefix + s.m_savedAt + "  " + s.m_title + "\n";
        }
        if (output) output->emitContent(out);
    }
    return true;
}

bool cmdResume(const std::string&, const std::string& args,
               CLFAgentLoop& agent, const std::string& historyDir,
               ICLFOutput* output,
               CLFBackgroundShellManager* backgroundShell = nullptr,
               CLFSubagentManager* subagents = nullptr) {
    // J5: [当前] 标记重定义（§八 补丁 6）——活跃文件路径匹配（不排除，可 resume）
    const std::string activeFile = agent.getActiveSessionFile();
    auto sessions = CLFSessionManager::list(historyDir, 10,
        activeFile.empty() ? nullptr : &activeFile);
    if (sessions.empty()) {
        if (output) output->emitContent("  ⎿ 暂无已保存的会话\n");
        return true;
    }
    if (args.empty()) {
        std::string out = "\n● 会话列表\n";
        for (size_t i = 0; i < sessions.size(); ++i) {
            std::string tag = sessions[i].m_isLatest ? " [当前]" : "";
            out += "  ⎿ [" + std::to_string(i + 1) + "] "
                + sessions[i].m_savedAt + "  " + sessions[i].m_title + tag + "\n";
        }
        if (output) output->emitContent(out);
    } else {
        int idx = 0;
        try { idx = std::stoi(args); } catch (...) {}
        if (idx >= 1 && idx <= static_cast<int>(sessions.size())) {
            // 分册 2 块 3：回显重做——restoreSession 重建 context（数据层）→
            // CLFSessionReplayer 重放 History* 事件 → 适配器渲染折叠块
            // （与正常对话同一渲染路径；core/UI 两套显示逻辑消灭）
            const std::string target = sessions[idx - 1].m_path;
            if (backgroundShell) backgroundShell->cancelAllAndJoin("resume");
            if (subagents) subagents->cancelAllAndJoin("resume");
            if (agent.restoreSession(target)) {
                if (auto* bus = agent.eventBus()) {
                    CLFSessionReplayer::replay(target, bus);
                }
                if (backgroundShell) (void)backgroundShell->reconcileSession(target);
                if (subagents) (void)subagents->reconcileSession(target);
                // F18: 恢复后状态点回到干净状态
                if (output) output->setStatusKind(ICLFOutput::StatusKind::None);
            } else {
                if (output) output->emitContent("✗ 恢复失败\n");
            }
        } else {
            if (output) output->emitContent("✗ 无效序号: " + args + "\n");
        }
    }
    return true;
}

// ============================================================================
// 版本信息
// ============================================================================

bool cmdVersion(const std::string&, const std::string&,
                CLFAgentLoop&, const std::string&,
                ICLFOutput* output) {
    // 三态契约：不存在→"unknown"；存在但读失败→""（此处保持现状兜底
    // "unknown"）；正常→首行。输出形制与改前逐字一致（启动横幅批次）
    std::string version = CLFConfigLoader::readVersionFile();
    if (version.empty()) version = "unknown";
    if (output) output->emitContent("● CLFCode " + version + "\n");
    return true;
}

// ============================================================================
// 项目初始化
// ============================================================================

bool cmdInit(const std::string&, const std::string&,
             CLFAgentLoop&, const std::string&,
             ICLFOutput* output) {
    // u8string：string() 按 ANSI 代码页转窄字符，中文路径乱码（v0.4.2 修复）
    std::string projectRoot = std::filesystem::current_path().u8string();
    std::string rulesPath = projectRoot + "/PROJECTRULES.md";

    if (std::filesystem::exists(rulesPath)) {
        if (output) output->emitContent(
            "● PROJECTRULES.md 已存在: " + rulesPath + "\n");
        return true;
    }

    // 生成初始模板
    // u8path 构造 + u8string：窄字符 path 构造按 ANSI 代码页解码，中文目录名乱码
    std::string projectName = std::filesystem::u8path(projectRoot).filename().u8string();
    std::string templateContent =
        "# " + projectName + " 项目规则\n"
        "\n"
        "> 此文件由 `/init` 自动生成，用于告诉 CLFCode 该项目的约定和规范。\n"
        "> 模型会在每次对话中读取此文件，请根据项目实际情况修改。\n"
        "> **建议控制在 128 行以内**，超过部分可能被截断，无法被模型感知。\n"
        "\n"
        "## 项目概述\n"
        "<!-- 简要描述项目目标和范围 -->\n"
        "\n"
        "## 技术栈\n"
        "<!-- 例如：C++17 / CMake / Ninja -->\n"
        "\n"
        "## 编码规范\n"
        "<!-- 命名规则、代码风格、lint 规则等 -->\n"
        "\n"
        "## 架构约定\n"
        "<!-- 模块划分、依赖方向、设计模式等 -->\n"
        "\n"
        "## 构建与测试\n"
        "<!-- 构建命令、测试框架、CI 流程等 -->\n"
        "\n"
        "## 注意事项\n"
        "<!-- 容易踩坑的地方、特殊约束等 -->\n";

    std::error_code ec;
    if (!std::filesystem::exists(projectRoot, ec)) {
        std::filesystem::create_directories(projectRoot, ec);
    }

    std::ofstream file(rulesPath);
    if (!file.is_open()) {
        if (output) output->emitContent(
            "✗ 无法创建 PROJECTRULES.md: " + rulesPath + "\n");
        return true;
    }
    file << templateContent;
    file.close();

    if (output) output->emitContent(
        "✓ 已创建 PROJECTRULES.md → " + rulesPath + "\n"
        "  请根据项目情况编辑此文件。\n");
    return true;
}

// ============================================================================
// 插件管理（2.2c，2026-09-21）
// ============================================================================

// /plugin [list|load <目标>|unload <目标>|reload <目标>]
// 目标 = 插件名 或 list 中的序号（1 基）——2.2c UX 增强 2026-09-21：
// 状态表三态（已加载/已卸载/已禁用）+ 幂等操作精确提示。
// quiesce 语义（2.1 §3.3 定案）：load/unload/reload 在对话进行中拒绝——
// 管理器不自行判断在途调用（它没有这个信息），busy 判定由 Repl 注入（AsyncSubmit）
bool cmdPlugin(const std::string&, const std::string& args,
               CLFAgentLoop&, const std::string&,
               ICLFOutput* output, CLF::CLFCore::CLFPluginManager* manager,
               std::function<bool()> isBusy) {
    auto emit = [&](const std::string& s) { if (output) output->emitContent(s); };
    if (!manager) {
        emit("✗ 插件系统未启用\n");
        return true;
    }
    // 子命令解析：无参 = list
    std::string sub;
    std::string target;
    {
        std::istringstream iss(args);
        iss >> sub >> target;
    }

    // 目标解析：纯数字 → 序号（1 基，状态表索引）；否则按插件名。
    // 返回是否解析成功；outName 为对应插件名
    auto resolveTarget = [&](const std::string& t, std::string& outName) -> bool {
        const auto entries = manager->listPluginEntries();
        if (t.empty()) {
            return false;
        }
        bool allDigits = std::all_of(t.begin(), t.end(),
                                     [](unsigned char c) { return std::isdigit(c); });
        if (allDigits) {
            const int idx = std::stoi(t);
            if (idx < 1 || static_cast<size_t>(idx) > entries.size()) {
                return false;
            }
            outName = entries[static_cast<size_t>(idx - 1)].name;
            return true;
        }
        outName = t;
        return true;
    };

    if (sub.empty() || sub == "list") {
        const auto entries = manager->listPluginEntries();
        if (entries.empty()) {
            emit("● 插件：无（全静态构建，插件目录无 DLL）\n");
        } else {
            emit("● 插件 " + std::to_string(entries.size()) + " 个:\n");
            for (size_t i = 0; i < entries.size(); ++i) {
                const auto& e = entries[i];
                std::string stateText;
                switch (e.state) {
                case CLF::CLFCore::CLFPluginManager::PluginState::Loaded:
                    stateText = "已加载"; break;
                case CLF::CLFCore::CLFPluginManager::PluginState::Unloaded:
                    stateText = "已卸载"; break;
                case CLF::CLFCore::CLFPluginManager::PluginState::Disabled:
                    stateText = "已禁用" + (e.error.empty() ? "" : ": " + e.error);
                    break;
                }
                std::string versionText =
                    e.state == CLF::CLFCore::CLFPluginManager::PluginState::Loaded
                        ? " v" + e.version : "";
                emit("  ⎿ " + std::to_string(i + 1) + " [" + stateText + "] "
                     + e.name + versionText + "\n");
            }
            emit("  ⎿ 操作: /plugin <load|unload|reload> <序号|插件名>\n");
        }
        return true;
    }

    // 变更类子命令：quiesce——对话进行中拒绝（§3.3 定案：调用方责任）
    if (sub == "load" || sub == "unload" || sub == "reload") {
        std::string name;
        if (!resolveTarget(target, name)) {
            emit("✗ 目标无效（序号越界或未指定）: " + target +
                 "——先 /plugin list 查看序号\n");
            return true;
        }
        if (isBusy && isBusy()) {
            CLFLogger::instance().info(
                "[Plugin] /plugin " + sub + " rejected: busy (AsyncSubmit submitting)");
            emit("✗ 对话进行中——回合结束后再执行 /plugin " + sub + "\n");
            return true;
        }

        // 幂等提示（2.2c UX 增强）：操作前查状态，重复操作给精确文案
        CLF::CLFCore::CLFPluginManager::PluginState state;
        if (manager->pluginState(name, state)) {
            if (sub == "load" && state == CLF::CLFCore::CLFPluginManager::PluginState::Loaded) {
                emit("✗ 已加载，无需重复加载: " + name + "\n");
                return true;
            }
            if (sub == "unload" && state == CLF::CLFCore::CLFPluginManager::PluginState::Unloaded) {
                emit("✗ 已卸载，无需重复卸载: " + name + "\n");
                return true;
            }
            if (sub == "unload" && state == CLF::CLFCore::CLFPluginManager::PluginState::Disabled) {
                emit("✗ 该插件处于禁用状态（未加载）: " + name + "\n");
                return true;
            }
        }

        bool ok = false;
        if (sub == "load")   ok = manager->load(name);
        if (sub == "unload") ok = manager->unload(name);
        if (sub == "reload") ok = manager->reload(name);
        emit(ok ? "✓ 已" + sub + ": " + name + "\n"
                : "✗ " + sub + " 失败（详见日志）: " + name + "\n");
        return true;
    }
    emit("未知子命令（应为 list/load/unload/reload）: " + sub + "\n");
    return true;
}

// B 后台 shell 管理命令（/background [list|on|off|kill <id|all>]）
bool cmdBackground(const std::string&, const std::string& args,
                   CLFAgentLoop&, const std::string&,
                   ICLFOutput* output,
                   CLFBackgroundShellManager* backgroundShell) {
    auto emit = [output](const std::string& s) {
        if (output) output->emitContent(s);
    };
    if (!backgroundShell) {
        emit("后台任务管理器未装配（交互模式可用）\n");
        return true;
    }
    std::string s = args;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    if (s.empty() || s == "list") {
        const auto tasks = backgroundShell->listTasks();
        if (tasks.empty()) {
            emit("没有正在运行的后台任务\n");
            return true;
        }
        const auto now = std::chrono::steady_clock::now();
        for (const auto& t : tasks) {
            const long long secs = std::chrono::duration_cast<std::chrono::seconds>(
                now - t.m_startedAt).count();
            emit("▶ " + t.m_taskId + " · " + t.m_label + " · Running · "
                 + std::to_string(secs < 0 ? 0 : secs) + "s\n");
        }
        return true;
    }
    if (s == "on" || s == "off") {
        const bool on = (s == "on");
        backgroundShell->setAutoWake(on);
        emit(std::string("后台任务自动唤醒：") + (on ? "开" : "关") + "\n");
        return true;
    }
    if (s.rfind("kill", 0) == 0 && (s.size() == 4 || s[4] == ' ' || s[4] == '\t')) {
        std::string target = s.size() > 4 ? s.substr(4) : std::string();
        const auto first = target.find_first_not_of(" \t");
        target = (first == std::string::npos) ? "" : target.substr(first);
        if (target.empty()) {
            emit("用法：/background kill <id|all>\n");
            return true;
        }
        if (target == "all") {
            const int n = backgroundShell->cancelAll("kill");
            emit("已请求取消 " + std::to_string(n) + " 个后台任务（进程树将被终止）\n");
            return true;
        }
        if (backgroundShell->cancel(target, "kill")) {
            emit("已请求取消 " + target + "（进程树将被终止）\n");
        } else {
            emit("无法取消：任务不存在或已结束 " + target + "\n");
        }
        return true;
    }
    emit("用法：/background [list|on|off|kill <id|all>]\n");
    return true;
}

bool cmdSubagent(const std::string&, const std::string& args,
                 CLFAgentLoop&, const std::string&, ICLFOutput* output,
                 CLFSubagentManager* subagents) {
    auto emit = [output](const std::string& s) { if (output) output->emitContent(s); };
    if (!subagents) {
        emit("子代理管理器未装配（交互模式可用）\n");
        return true;
    }
    std::string s = args;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    if (s.empty() || s == "list") {
        const auto tasks = subagents->listTasks();
        const auto recent = subagents->listRecent();
        if (tasks.empty() && recent.empty()) { emit("没有正在运行或最近完成的子任务\n"); return true; }
        if (!tasks.empty()) {
            const auto now = std::chrono::steady_clock::now();
            for (const auto& t : tasks) {
                const long long secs = std::chrono::duration_cast<std::chrono::seconds>(
                    now - t.m_startedAt).count();
                emit("▶ " + t.m_taskId + " · " + t.m_name + " · Running · depth "
                     + std::to_string(t.m_depth) + " · " + std::to_string(secs < 0 ? 0 : secs) + "s\n");
            }
        }
        if (!recent.empty()) {
            emit("● 最近完成（最多显示最近 10 条）\n");
            const size_t start = recent.size() > 10 ? recent.size() - 10 : 0;
            for (size_t i = start; i < recent.size(); ++i) {
                const auto& c = recent[i];
                const char* st = c.m_info.m_status == CLFSubagentStatus::Completed ? "Completed"
                               : c.m_info.m_status == CLFSubagentStatus::Cancelled ? "Cancelled" : "Failed";
                emit(std::string("✓ ") + c.m_info.m_taskId + " · " + c.m_info.m_name + " · " + st
                     + " · " + std::to_string(c.m_durationMs) + "ms · "
                     + std::to_string(c.m_info.m_tokens) + " tok\n");
            }
        }
        return true;
    }
    if (s == "on" || s == "off") {
        const bool on = (s == "on");
        subagents->setAutoWake(on);
        emit(std::string("子任务自动唤醒：") + (on ? "开" : "关") + "\n");
        return true;
    }
    if (s.rfind("kill", 0) == 0 && (s.size() == 4 || s[4] == ' ' || s[4] == '\t')) {
        std::string target = s.size() > 4 ? s.substr(4) : std::string();
        const auto first = target.find_first_not_of(" \t");
        target = (first == std::string::npos) ? "" : target.substr(first);
        if (target.empty()) { emit("用法：/subagent kill <id|all>\n"); return true; }
        if (target == "all") {
            const int n = subagents->activeCount();
            subagents->cancelAll("kill");
            emit("已请求取消 " + std::to_string(n) + " 个子任务\n");
            return true;
        }
        if (subagents->cancel(target, "kill")) emit("已请求取消 " + target + "\n");
        else emit("无法取消：任务不存在或已结束 " + target + "\n");
        return true;
    }
    emit("用法：/subagent [list|on|off|kill <id|all>]\n");
    return true;
}

} // anonymous namespace

// V2a /tasks：只读 Hub active-only 快照，与 F2 面板共用 buildActivityPanel
// 投影（排序/8行/溢出/空态词表）。不取消任务、不修改计数、不写会话。
bool cmdTasks(const std::string& args, ICLFOutput* output,
              const std::function<std::vector<CLF::CLFTypes::CLFActivityItem>()>& provider) {
    if (output) {
        if (!args.empty()) {
            output->emitContent("用法：/tasks\n");
            return true;
        }
        const auto items = provider ? provider() : std::vector<CLF::CLFTypes::CLFActivityItem>{};
        if (items.empty()) {
            output->emitContent(std::string(CLF::CLFView::kActivityEmptyText) + "\n");
            return true;
        }
        const long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const auto panel = CLF::CLFView::buildActivityPanel(
            items, nowMs, CLF::CLFView::kActivityPanelDefaultRows);
        std::string text;
        for (const auto& line : panel.m_lines) text += line + "\n";
        output->emitContent(text);
    }
    return true;
}

// ============================================================================
// 注册入口
// ============================================================================

void registerBuiltinCommands(CLFCommandDispatcher& dispatcher) {
    auto reg = [&](std::string name, std::string desc, CLFCommandHandler handler) {
        CLFCommand cmd;
        cmd.m_name        = std::move(name);
        cmd.m_description = std::move(desc);
        cmd.m_handler     = std::move(handler);
        dispatcher.registerCommand(std::move(cmd));
    };
    reg("/exit",    "退出并保存会话",
        [&dispatcher](const std::string& c, const std::string& a,
                      CLFAgentLoop& agent, const std::string& h,
                      ICLFOutput* output) -> bool {
            return cmdExit(c, a, agent, h, output, dispatcher.backgroundShellManager(),
                           dispatcher.subagentManager());
        });
    // 唯一维护（2026-09-21）：/help 经 lambda 捕获注册表——与 /plugin 同款
    // 注入模式。命令清单只维护 registerBuiltinCommands 一处。
    reg("/help",    "显示帮助信息",
        [&dispatcher](const std::string&, const std::string&,
                      CLFAgentLoop&, const std::string&,
                      ICLFOutput* output) -> bool {
            return cmdHelp(output, dispatcher.commands());
        });
    reg("/clear",   "保存会话并开始新对话",
        [&dispatcher](const std::string& c, const std::string& a,
                      CLFAgentLoop& agent, const std::string& h,
                      ICLFOutput* output) -> bool {
            return cmdClear(c, a, agent, h, output, dispatcher.backgroundShellManager(),
                            dispatcher.subagentManager());
        });
    reg("/background", "后台 shell 任务 /background [list|on|off|kill <id|all>]",
        [&dispatcher](const std::string& c, const std::string& a,
                      CLFAgentLoop& agent, const std::string& h,
                      ICLFOutput* output) -> bool {
            return cmdBackground(c, a, agent, h, output,
                                 dispatcher.backgroundShellManager());
        });
    reg("/subagent", "子代理任务 /subagent [list|on|off|kill <id|all>]",
        [&dispatcher](const std::string& c, const std::string& a,
                      CLFAgentLoop& agent, const std::string& h,
                      ICLFOutput* output) -> bool {
            return cmdSubagent(c, a, agent, h, output, dispatcher.subagentManager());
        });
    reg("/tasks", "查看正在运行的任务（只读，与 F2 同投影）",
        [&dispatcher](const std::string&, const std::string& args,
                      CLFAgentLoop&, const std::string&,
                      ICLFOutput* output) -> bool {
            return cmdTasks(args, output, [&dispatcher] { return dispatcher.activityItems(); });
        });
    // 2.2c：/plugin——handler 经 lambda 拿 dispatcher 注入的 manager/busy
    // （命令签名固定 5 参，注入通道见 CLFCommandDispatcher 构造）
    reg("/plugin",  "插件管理 /plugin [list|load|unload|reload <名>]",
        [&dispatcher](const std::string&, const std::string& args,
                      CLFAgentLoop& agent, const std::string& historyDir,
                      ICLFOutput* output) -> bool {
            // isBusy 动态查询（调用时经 dispatcher → Repl 注入的回调）
            // 注意参数顺序：cmdPlugin(命令名, args, ...)——args 在第 2 参
            return cmdPlugin("", args, agent, historyDir, output,
                             dispatcher.pluginManager(),
                             [&dispatcher]() { return dispatcher.busy(); });
        });
    reg("/model",   "显示或切换当前模型 /model <模型名>",   cmdModel);
    reg("/vision",  "查看/开关图片输入 /vision [on|off]",   cmdVision);
    reg("/computer", "查看/开关电脑自动操作 /computer [on|off|status]", cmdComputer);
    reg("/mode",    "切换安全模式 /mode <auto|analyze|edit|manual>", cmdMode);
    reg("/config",  "显示当前配置信息",                     cmdConfig);
    reg("/context", "显示上下文用量",                       cmdContext);
    reg("/skill",   "知识库管理 /skill [list|<name>]",     cmdSkill);
    reg("/history", "显示最近保存的会话",                   cmdHistory);
    reg("/resume",  "恢复指定会话 /resume <n>",
        [&dispatcher](const std::string& c, const std::string& a,
                      CLFAgentLoop& agent, const std::string& h,
                      ICLFOutput* output) -> bool {
            return cmdResume(c, a, agent, h, output, dispatcher.backgroundShellManager(),
                             dispatcher.subagentManager());
        });
    reg("/init",    "初始化项目规则 PROJECTRULES.md",        cmdInit);
    reg("/version", "显示 CLFCode 版本号",                  cmdVersion);
}

} // namespace CLF::CLFTUI
