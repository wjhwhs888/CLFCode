// CLFSearchContent.hpp — 文件内容搜索工具
// 递归目录，逐行匹配，跳过忽略目录和超大文件

#pragma once

#include <functional>
#include <string>

namespace CLF::CLFTools {

// 搜索文件内容，返回 file:line: content 格式
// pattern:  纯文本匹配
// directory: 搜索根目录
// fileTypes: 逗号分隔扩展名（如 ".cpp,.h"），空则不过滤
// isCancelled：取消查询（2026-09-23 中断时效性 A2）——每个目录项/每行一个
// 检查点；为空 = 不可取消（向后兼容）；命中 → 停止遍历并带中断标记
// 后端权威搜索统计（可选 out）：matchedLineCount=有效返回命中行累计（含head/tail折叠掉的
// 中间行），matchedFileCount=产生这些命中的去重文件数；countsComplete=false 时两数是
// 已找到的下界（截断500/中断/跳过超大文件），不得当全量。
struct CLFSearchResultStats {
    bool m_valid = false;             // pattern/目录校验通过，结果可统计
    int m_matchedLineCount = 0;
    int m_matchedFileCount = 0;
    bool m_countsComplete = false;
    bool m_truncated = false;         // 达500行上限（既有标记）；中断/跳过大文件也会complete=false
    bool m_interrupted = false;
};

std::string searchContent(const std::string& pattern,
                          const std::string& directory,
                          const std::string& fileTypes,
                          const std::function<bool()>& isCancelled = {},
                          CLFSearchResultStats* stats = nullptr);

} // namespace CLF::CLFTools
