// CLFSearchToolHandler.cpp — search_content handler 共享实现（2.3，2026-09-21）
// 自 CLFBuiltinTools.cpp 迁入（逻辑原样保真——纯文本匹配语义不变）。

#include "CLFTools/CLFSearchToolHandler.hpp"

#include <nlohmann/json.hpp>

#include "CLFCapabilities/CLFHandlerScaffold.hpp"   // withHandlerScaffold（2.2a 能力域共享）
#include "CLFTools/CLFSearchContent.hpp"

namespace CLF::CLFTools {

std::string searchContentToolHandler(const std::string& args,
                                     const std::function<bool()>& isCancelled) {
    return CLF::CLFCapabilities::withHandlerScaffold(
        args, [&isCancelled](const nlohmann::json& params, nlohmann::json& result) {
            std::string pattern   = params.value("pattern", "");
            std::string directory = params.value("directory", ".");
            std::string fileTypes = params.value("fileTypes", "");
            result["success"] = true;
            CLFSearchResultStats stats;
            result["content"] = searchContent(pattern, directory, fileTypes, isCancelled, &stats);
            // 后端统计随结果JSON追加（不改既有content/文本语义）；校验失败(空pattern/
            // 非目录)无有效统计则不填，不造0。countsComplete=false时只是已找到下界。
            if (stats.m_valid) {
                result["matchedLineCount"] = stats.m_matchedLineCount;
                result["matchedFileCount"] = stats.m_matchedFileCount;
                result["countsComplete"] = stats.m_countsComplete;
            }
        });
}

} // namespace CLF::CLFTools
