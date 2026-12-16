// CLFBuiltinTools.hpp — 内置工具注册
// 将所有内置工具（文件操作、命令执行、系统信息等）一次性注册到 Agent
//
// example:
//   CLF::CLFCore::CLFAgentLoop agent(config);
//   CLF::CLFTools::registerBuiltinTools(agent);

#pragma once

#include <string>

namespace CLF::CLFCore {
class CLFAgentLoop;
}

namespace CLF::CLFCore {
class CLFPluginManager;   // 2.2b：registerPluginTools 参数（前向声明）
class CLFSubagentManager; // S2：subagent 工具（前向声明）
} // namespace CLF::CLFCore

namespace CLF::CLFTools {

// 向 Agent 注册 core 内建工具（2.2b：fileops 4 工具已随域迁插件——
// read/write/edit/list 经 registerPluginTools 装配；其余 5 个迁 2.3）
// 包括：search_content, execute_command, get_current_time, echo,
//       todo_write, compress_context
// S2：subagentManager 非空时追加注册 `subagent`；默认 nullptr 保持旧调用零改动。
void registerBuiltinTools(CLF::CLFCore::CLFAgentLoop& agent,
                          CLF::CLFCore::CLFSubagentManager* subagentManager = nullptr);

// 统一确认主题：ask_user_question 只在交互根会话注册（不注册子代理/非交互）。
void registerAskUserQuestionTool(CLF::CLFCore::CLFAgentLoop& agent);
std::string askUserQuestionHandlerImpl(const std::string& argsJson,
                                       CLF::CLFCore::CLFAgentLoop& agent);

// 2.2b：从插件管理器收集 tool.provider 元数据装配注册。
// handler 捕获 manager 引用、调用时经 getService 查询（不缓存服务指针——
// 卸载后调用走兜底错误文本，分册验证点 4）
void registerPluginTools(CLF::CLFCore::CLFAgentLoop& agent,
                         CLF::CLFCore::CLFPluginManager& manager);

// todo_write handler——暴露仅为单测可达（qa_CLFBuiltinTools B4），
// 正常使用经 registerBuiltinTools 注册的工具
// example:
//   auto result = todoWriteHandlerImpl(R"({"action":"list"})", agent);
std::string todoWriteHandlerImpl(const std::string& args,
                                 CLF::CLFCore::CLFAgentLoop& agent);

// ============================================================================
// 内部辅助函数——暴露仅为单测可达，正常使用无需直接调用
// ============================================================================
namespace detail {

// EX-05 插件边界：插件仅可声明旧 risk 0/1/2，且不得占用 computer_ 保留前缀。
bool pluginToolDeclarationAllowed(const std::string& name, int risk, std::string& reason);

//判定路径是否位于工作区（cwd）之内（S2-1）
// 用 weakly_canonical 跟随 symlink/junction，防软链接逃逸；
// 逐段比较而非字符串前缀，避免 "proj-evil" 被误判在 "proj" 内
// example:
//   std::string err;
//   if (!detail::isWithinWorkspace(path, err)) reject(err);
bool isWithinWorkspace(const std::string& path, std::string& outError);

//判定命令退出码是否应视为成功（S2-3 退出码白名单）
// grep/rg/findstr/diff/fc 的退出码 1 表示"无匹配/有差异"，属正常结果
// example:
//   detail::exitCodeMeansSuccess("grep foo a.txt", 1);  // true
bool exitCodeMeansSuccess(const std::string& command, int exitCode);

//按行切片（offset 为 0 基起始行，limit<=0 表示取到末尾）
// example:
//   detail::sliceLines(content, 10, 20);  // 第 10-29 行
std::string sliceLines(const std::string& content, int offset, int limit);

} // namespace detail

} // namespace CLF::CLFTools
