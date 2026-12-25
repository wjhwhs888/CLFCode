// CLFToolExecutor.cpp — 工具调用执行器实现
// 包含 Write 工具的 diff 预览、TOCTOU 校验、确认流程

#include "CLFCore/CLFToolExecutor.hpp"
#include "CLFCore/CLFComputerUseManager.hpp"
#include "CLFCore/CLFConsentManager.hpp"
#include "CLFCore/CLFToolScheduler.hpp"   // 分册 3：execute 兼容壳 = 串行调度
#include "CLFCore/CLFLogger.hpp"
#include "CLFTypes/CLFTextUtil.hpp"
#include "CLFTypes/CLFEventBus.hpp"   // 步骤 2：ToolStarted/ToolFinished 双轨发射
#include "CLFTypes/CLFEvents.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "CLFCapabilities/FileOps/CLFDiff.hpp"
#include "CLFPluginApi/CLFFileService.hpp"

namespace CLF::CLFCore {

// ============================================================================
namespace {

// 从工具参数 JSON 中提取关键参数用于显示
// A2：字节级 substr 截断 → utf8SafeHead/Tail（显示场景，不劈半多字节；阈值语义保留）
std::string extractKeyParam(const std::string& argsJson) {
    try {
        auto args = nlohmann::json::parse(argsJson);
        if (args.contains("path") && args["path"].is_string()) {
            std::string p = args["path"].get<std::string>();
            if (p.size() > 55) p = CLFTextUtil::utf8SafeTail(p, 52, "...");
            return p;
        }
        if (args.contains("command") && args["command"].is_string()) {
            std::string cmd = args["command"].get<std::string>();
            while (!cmd.empty() && cmd.front() == ' ') cmd.erase(0, 1);
            if (cmd.size() > 55) cmd = CLFTextUtil::utf8SafeHead(cmd, 52, "...");
            return cmd;
        }
        if (args.contains("url") && args["url"].is_string()) {
            std::string u = args["url"].get<std::string>();
            if (u.size() > 55) u = CLFTextUtil::utf8SafeTail(u, 52, "...");
            return u;
        }
        if (args.contains("pattern") && args["pattern"].is_string()) {
            std::string p = args["pattern"].get<std::string>();
            if (p.size() > 55) p = CLFTextUtil::utf8SafeHead(p, 52, "...");
            return p;
        }
        if (args.contains("message") && args["message"].is_string()) {
            std::string m = args["message"].get<std::string>();
            if (m.size() > 55) m = CLFTextUtil::utf8SafeHead(m, 52, "...");
            return m;
        }
    } catch (...) {}
    if (argsJson.empty() || argsJson == "{}" || argsJson == "[]") return "";
    if (argsJson.size() > 60) return CLFTextUtil::utf8SafeHead(argsJson, 57, "...");
    return argsJson;
}

// 多模态 v2.4 §4.3/§4.11：从工具结果 JSON 抽取 images 并剥离该字段。
// 只有实际工具身份 read_file 可产生普通读图附件；宿主强制 source，不信任
// 生产者 JSON 自报值。其它工具（含未来 CUA 的专用路径尚未接线时）的 images
// 一律剥离且不读取路径、不附图。返回 false = 非对象/无 images 字段，内容原样。
bool extractAndStripImages(const std::string& toolName, std::string& content,
                           std::vector<CLFImageRef>& outImages) {
    outImages.clear();
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(content);
    } catch (...) {
        return false;
    }
    if (!j.is_object()) return false;
    auto imagesIt = j.find("images");
    if (imagesIt == j.end()) return false;

    if (toolName == "read_file" && imagesIt->is_array()) {
        for (const auto& item : *imagesIt) {
            if (!item.is_object()) continue;
            CLFImageRef ref;
            auto pathIt = item.find("path");
            auto mimeIt = item.find("mime");
            if (pathIt == item.end() || !pathIt->is_string()) continue;
            if (mimeIt == item.end() || !mimeIt->is_string()) continue;
            ref.m_path = pathIt->get<std::string>();
            ref.m_mimeType = mimeIt->get<std::string>();
            auto sizeIt = item.find("size");
            if (sizeIt != item.end()) {
                if (sizeIt->is_number_unsigned()) {
                    ref.m_sizeBytes = sizeIt->get<std::uintmax_t>();
                } else if (sizeIt->is_number_integer() && sizeIt->get<long long>() >= 0) {
                    ref.m_sizeBytes = static_cast<std::uintmax_t>(sizeIt->get<long long>());
                }
            }
            if (ref.m_path.empty() || ref.m_mimeType.empty()) continue;
            ref.m_source = "tool:read_file";   // 宿主按实际工具身份强制赋值
            outImages.push_back(std::move(ref));
        }
    } else if (toolName == "computer_screenshot" && imagesIt->is_array()) {
        // CUA v2.4 §4.11：source 由宿主工具身份强制赋值，transient tag 仅内存保留。
        for (const auto& item : *imagesIt) {
            if (!item.is_object()) continue;
            const auto pathIt = item.find("path");
            const auto mimeIt = item.find("mime");
            if (pathIt == item.end() || !pathIt->is_string() || mimeIt == item.end() ||
                !mimeIt->is_string() || mimeIt->get<std::string>() != "image/png") continue;
            CLFImageRef ref;
            ref.m_path = pathIt->get<std::string>();
            ref.m_mimeType = "image/png";
            const auto sizeIt = item.find("size");
            if (sizeIt != item.end()) {
                if (sizeIt->is_number_unsigned()) ref.m_sizeBytes = sizeIt->get<std::uintmax_t>();
                else if (sizeIt->is_number_integer() && sizeIt->get<long long>() >= 0)
                    ref.m_sizeBytes = static_cast<std::uintmax_t>(sizeIt->get<long long>());
            }
            const auto genIt = item.find("generation");
            const auto seqIt = item.find("captureSeq");
            if (genIt != item.end() && genIt->is_number_unsigned())
                ref.m_cuaCaptureTag.m_generation = genIt->get<std::uint64_t>();
            if (seqIt != item.end() && seqIt->is_number_unsigned())
                ref.m_cuaCaptureTag.m_captureSeq = seqIt->get<std::uint64_t>();
            if (ref.m_path.empty()) continue;
            ref.m_source = "tool:computer_screenshot";
            outImages.push_back(std::move(ref));
        }
    }
    j.erase("images");
    content = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    return true;
}

// 软降落提示写入工具结果 JSON 的 content 文本（模型可见）；非 JSON 兜底追加。
void appendImageGateNotice(std::string& content, const std::string& notice) {
    try {
        auto j = nlohmann::json::parse(content);
        if (j.is_object()) {
            auto it = j.find("content");
            if (it != j.end() && it->is_string()) {
                std::string text = it->get<std::string>();
                if (!text.empty()) text += "\n";
                text += notice;
                *it = std::move(text);
            } else {
                j["content"] = notice;
            }
            content = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            return;
        }
    } catch (...) {
    }
    if (!content.empty()) content += "\n";
    content += notice;
}

// formatToolResult/ToolResultDisplay 已上提 CLFTextUtil（分册 4 渲染切轨——
// 适配器与 core 同函数重算 ✓/✗ 行，单点维护防口径漂移）

// ============================================================================
// Diff 预览相关结构
// ============================================================================

struct FileSnapshot {
    std::string content;
    uint64_t mtime = 0;
    uint64_t size  = 0;
};

struct WritePreview {
    bool valid = false;
    bool existed = false;   // 目标文件在预览前是否可读（区分 create 与 update）
    std::string filePath;
    std::string errorMsg;
    FileSnapshot oldSnapshot;
    std::string newContent;
    std::vector<CLF::CLFTools::CLFDiffLine> diffLines;
    CLF::CLFTools::CLFDiffStats diffStats;
};

// ============================================================================
// ICLFFileService 回调接收器（C1 接口化）
// ctx 聚合结构 + 静态回调转发（无捕获 → POD 函数指针）
// ============================================================================

// previewEdit 接收：新内容 + 错误
struct EditCollector {
    std::string newContent;
    std::string error;
};

void onSnapContent(void* ctx, const char* data, size_t len) {
    static_cast<FileSnapshot*>(ctx)->content.append(data, len);
}

void onEditContent(void* ctx, const char* data, size_t len) {
    static_cast<EditCollector*>(ctx)->newContent.append(data, len);
}

void onEditError(void* ctx, const char* msg) {
    static_cast<EditCollector*>(ctx)->error = msg;
}

void onPreviewDiffLine(void* ctx, int op, int oldLineNo, int newLineNo, const char* text) {
    auto* p = static_cast<WritePreview*>(ctx);
    p->diffLines.push_back({static_cast<CLF::CLFTools::CLFDiffOp>(op),
                            oldLineNo, newLineNo, text});
}

void onPreviewDiffStats(void* ctx, int added, int removed, int hunks,
                        int truncated, const char* truncReason) {
    auto* s = &static_cast<WritePreview*>(ctx)->diffStats;
    s->added     = added;
    s->removed   = removed;
    s->hunks     = hunks;
    s->truncated = truncated != 0;
    s->truncReason = truncReason ? truncReason : "";
}

// ============================================================================
// prepareWritePreview — 设计 §2.1 Step 1
// ============================================================================

WritePreview prepareWritePreview(CLF::CLFPluginApi::ICLFFileService* fileService,
                                 const CLFToolCall& call) {
    WritePreview preview;
    try {
        auto args = nlohmann::json::parse(call.m_arguments);
        preview.filePath = args.value("path", "");

        // 读取旧文件快照（C1：经 ICLFFileService 回调接收。
        // 读失败静默 = 行为保真——现状忽略 readFileWithSnapshot 返回值，
        // 文件不存在 → 空快照 → "新文件"语义，故 readCb 不设 onError）
        CLF::CLFPluginApi::CLFFileCallbacks readCb;
        readCb.onContent = onSnapContent;
        CLF::CLFPluginApi::CLFFileInfo info;
        preview.existed = fileService->readFile(preview.filePath.c_str(), &info,
                                                &preview.oldSnapshot, &readCb);
        preview.oldSnapshot.mtime = info.mtime;
        preview.oldSnapshot.size  = info.size;

        // 准备新旧内容
        std::string oldContent = preview.oldSnapshot.content;
        std::string newContent;

        // B1-7 复查：此处为 write_file/edit_file 的**行为分支**（覆盖 vs 替换，
        // 非分类语义，m_risk 同为 Write 无法区分）——保留名字匹配
        if (call.m_name == "write_file") {
            newContent = args.value("content", "");
            preview.newContent = newContent;
        } else if (call.m_name == "edit_file") {
            std::string oldStr = args.value("old_string", "");
            std::string newStr = args.value("new_string", "");
            EditCollector editCol;
            CLF::CLFPluginApi::CLFFileCallbacks editCb;
            editCb.onContent = onEditContent;
            editCb.onError   = onEditError;
            if (!fileService->previewEdit(oldContent.data(), oldContent.size(),
                                          oldStr.c_str(), newStr.c_str(),
                                          &editCol, &editCb)) {
                preview.valid = false;
                preview.errorMsg = std::move(editCol.error);
                return preview;
            }
            newContent = editCol.newContent;
            preview.newContent = std::move(editCol.newContent);
        } else {
            preview.valid = false;
            preview.errorMsg = "not a write tool";
            return preview;
        }

        // 计算 diff（C1：行流 + 统计经回调直写 preview）
        CLF::CLFPluginApi::CLFFileCallbacks diffCb;
        diffCb.onDiffLine = onPreviewDiffLine;
        diffCb.onStats    = onPreviewDiffStats;
        fileService->computeDiff(oldContent.c_str(), newContent.c_str(),
                                 5, &preview, &diffCb);
        preview.valid = true;
        return preview;
    } catch (const std::exception& e) {
        preview.valid = false;
        preview.errorMsg = std::string("prepareWritePreview error: ") + e.what();
        return preview;
    }
}

// ============================================================================
// buildDiffLines — 构建 diff 渲染行列表（分册 4 渲染切轨：原 renderDiff 的
// 条目构建 + 截断——直调发射移除，行列表经 DiffPreview 事件传适配器）
// ============================================================================

std::vector<std::pair<std::string, int>> buildDiffLines(const WritePreview& preview,
                                                        std::size_t maxDisplayEntries = 32) {
    const auto& diff  = preview.diffLines;
    const auto& stats = preview.diffStats;
    using LS = CLF::CLFTypes::ICLFContentOutput::LineStyle;
    std::vector<std::pair<std::string, int>> lines;

    if (diff.empty() && !stats.truncated) return lines;

    // 摘要行
    if (stats.truncated) {
        lines.push_back({"  ⎿  " + stats.truncReason, static_cast<int>(LS::Context)});
    } else if (stats.added + stats.removed > 0) {
        std::string info = "  ⎿  +" + std::to_string(stats.added)
                         + " -" + std::to_string(stats.removed);
        if (stats.hunks > 0)
            info += " in " + std::to_string(stats.hunks) + " hunk" + (stats.hunks > 1 ? "s" : "");
        lines.push_back({info, static_cast<int>(LS::Context)});
    }

    if (stats.truncated && diff.empty()) return lines;
    if (diff.empty()) return lines;

    // 第一遍：标记 hunk 边界
    int total = static_cast<int>(diff.size());
    std::vector<int> hunkId(total, -1);
    int curHunk = 0;

    for (int i = 0; i < total; ++i) {
        bool isSkip = (diff[i].text == "..." ||
                       diff[i].text.find("... (") == 0);
        if (isSkip) continue;
        bool isChange = (diff[i].op == CLF::CLFTools::CLFDiffOp::Add ||
                         diff[i].op == CLF::CLFTools::CLFDiffOp::Remove);
        if (isChange && hunkId[i] == -1) {
            int lo = i;
            while (lo > 0 && (i - lo) < 5 && diff[lo - 1].op == CLF::CLFTools::CLFDiffOp::Keep && diff[lo - 1].text != "...") --lo;
            int hi = i;
            while (hi < total - 1 && diff[hi + 1].op == CLF::CLFTools::CLFDiffOp::Keep && diff[hi + 1].text != "...") ++hi;
            int end = hi;
            for (; end < total; ++end) {
                if (diff[end].op == CLF::CLFTools::CLFDiffOp::Keep && diff[end].text != "...") {
                    bool hasNearChange = false;
                    for (int c = end + 1; c <= std::min(total - 1, end + 5); ++c) {
                        if (diff[c].op != CLF::CLFTools::CLFDiffOp::Keep) { hasNearChange = true; break; }
                    }
                    if (!hasNearChange) { --end; break; }
                } else if (diff[end].text == "..." || diff[end].text.find("... (") == 0) {
                    --end; break;
                }
            }
            if (end >= total) end = total - 1;
            for (int k = lo; k <= end; ++k)
                if (hunkId[k] == -1) hunkId[k] = curHunk;
            ++curHunk;
        }
    }

    // 第二遍：收集渲染条目（@@ 头、... 分隔、行号+内容），再统一截断与发射
    struct RenderEntry {
        std::string text;
        LS style;
    };
    std::vector<RenderEntry> entries;
    int lastHunk = -1;
    for (int i = 0; i < total; ++i) {
        const auto& line = diff[i];

        if (hunkId[i] != -1 && hunkId[i] != lastHunk) {
            lastHunk = hunkId[i];
            int oStart = 0, nStart = 0;
            for (int k = i; k < total && hunkId[k] == lastHunk; ++k) {
                if (diff[k].oldLineNo > 0 && oStart == 0) oStart = diff[k].oldLineNo;
                if (diff[k].newLineNo > 0 && nStart == 0) nStart = diff[k].newLineNo;
            }
            char buf[64];
            snprintf(buf, sizeof(buf), "  @@ -%d +%d @@",
                     oStart > 0 ? oStart : (nStart > 0 ? nStart : 1),
                     nStart > 0 ? nStart : (oStart > 0 ? oStart : 1));
            entries.push_back({buf, LS::Context});
        }

        if (hunkId[i] == -1) continue;

        if (line.text == "...") {
            entries.push_back({"  ...", LS::Context});
            lastHunk = -1;
            continue;
        }
        if (line.text.find("... (") == 0) {
            entries.push_back({"  " + line.text, LS::Context});
            lastHunk = -1;
            continue;
        }

        char numBuf[16];
        LS style = LS::Context;
        switch (line.op) {
        case CLF::CLFTools::CLFDiffOp::Add:
            snprintf(numBuf, sizeof(numBuf), " %4d + ", line.newLineNo);
            style = LS::Add;
            break;
        case CLF::CLFTools::CLFDiffOp::Remove:
            snprintf(numBuf, sizeof(numBuf), " %4d - ", line.oldLineNo);
            style = LS::Remove;
            break;
        case CLF::CLFTools::CLFDiffOp::Keep:
        default:
            snprintf(numBuf, sizeof(numBuf), " %4d   ", line.newLineNo);
            style = LS::Context;
            break;
        }
        entries.push_back({std::string(numBuf) + line.text, style});
    }

    // P0-2B: UI 侧 head/tail 截断（dsh 模式：前 16 + 标记 + 后 16，公共 headTailCapWithMarker）。
    // maxDisplayEntries==0 表示不裁剪（UI 大 diff 折叠/详情用独立事实，不改 legacy 32 行）。
    if (maxDisplayEntries > 0 && entries.size() > maxDisplayEntries) {
        size_t omitted = entries.size() - maxDisplayEntries;
        entries = headTailCapWithMarker(
            entries, RenderEntry{"  … 其余 " + std::to_string(omitted) + " 行", LS::Context});
    }
    // 分册 4：行列表产出（style 数值化——协议用数值，适配器各自映射）
    for (const auto& e : entries)
        lines.push_back({e.text, static_cast<int>(e.style)});
    return lines;
}

} // anonymous namespace

// 协议闭合 appendNotExecutedResults 已随调度循环迁至 CLFToolScheduler.cpp
// （execute 兼容壳经 CLFToolScheduler 调度，中断补位在调度器内完成）

// ============================================================================
// CLFToolExecutor 构造
// ============================================================================

CLFToolExecutor::CLFToolExecutor(std::vector<CLFTool>& tools,
                                 CLFSecurityPolicy& policy,
                                 std::function<bool(const std::string&)> confirmCallback,
                                 ToolStats& stats,
                                 CLF::CLFPluginApi::ICLFFileService* fileService,
                                 CLF::CLFTypes::ICLFContentOutput* contentOutput,
                                 CLF::CLFTypes::ICLFProgressOutput* progressOutput,
                                 std::atomic<bool>* interruptFlag,
                                 const CLFTimerLabels* labels,
                                 std::atomic<int>* thinkingSec,
                                 CLF::CLFTypes::CLFEventBus* eventBus,
                                 std::function<bool()> imageInputAllowed,
                                 CLFComputerUseManager* cuaManager,
                                 std::function<void(std::shared_ptr<CLFComputerUseAttempt>)> cuaAttemptObserver,
                                 CLFConsentManager* consentManager,
                                 std::string currentTurnId)
    : m_tools(tools)
    , m_securityPolicy(policy)
    , m_confirmCallback(std::move(confirmCallback))
    , m_stats(stats)
    , m_contentOutput(contentOutput)
    , m_progressOutput(progressOutput)
    , m_interruptFlag(interruptFlag)
    , m_labels(labels)
    , m_thinkingSec(thinkingSec)
    , m_fileService(fileService)
    , m_eventBus(eventBus)
    , m_imageInputAllowed(std::move(imageInputAllowed))
    , m_cuaManager(cuaManager)
    , m_cuaAttemptObserver(std::move(cuaAttemptObserver))
    , m_consentManager(consentManager)
    , m_currentTurnId(std::move(currentTurnId)) {
}

// ============================================================================
// 单工具三段（调度器驱动，分册 3 §3.1）+ 批次接口 + 串行兼容壳
// ============================================================================

CLFToolExecutor::~CLFToolExecutor() = default;

const CLFTool* CLFToolExecutor::findTool(const std::string& name) const {
    auto it = std::find_if(m_tools.begin(), m_tools.end(),
        [&](const CLFTool& t) { return t.m_name == name; });
    return it == m_tools.end() ? nullptr : &(*it);
}

std::string CLFToolExecutor::safeComputerUseKeyParam(const std::string& toolName,
                                                      const std::string& arguments) {
    std::string action = toolName.rfind("computer_", 0) == 0 ? toolName.substr(9) : std::string();
    bool actionOk = !action.empty() && action.size() <= 32;
    for (char c : action) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) { actionOk = false; break; }
    }
    if (!actionOk) action = "action";
    std::string token;
    try {
        const auto json = nlohmann::json::parse(arguments);
        if (json.is_object() && json.contains("window_id") && json["window_id"].is_string()) {
            const std::string candidate = json["window_id"].get<std::string>();
            bool tokenOk = !candidate.empty() && candidate.size() <= 128;
            for (char c : candidate) {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == ':' || c == '-' || c == '_')) { tokenOk = false; break; }
            }
            if (tokenOk) token = candidate;
        }
    } catch (...) {
        token.clear();
    }
    return token.empty() ? action : action + " window=" + token;
}

CLFToolExecutor::CuaResultView CLFToolExecutor::classifyComputerUseResult(const std::string& resultJson) {
    CuaResultView view;
    try {
        const auto json = nlohmann::json::parse(resultJson);
        if (!json.is_object() || !json.value("cua", false)) return view;
        if (!json.contains("status") || !json["status"].is_string()) return view;
        view.status = json["status"].get<std::string>();
        view.errorCode = json.value("error_code", std::string());
        if (view.status == "captured" || view.status == "ok") {
            view.semanticOk = true;
        } else if (view.status == "dispatched_unverified") {
            view.semanticOk = true;
            view.needsReverify = true;
        } else if (view.status == "partial" || view.status == "uncertain") {
            view.semanticOk = false;
            view.needsReverify = true;
            if (view.errorCode.empty()) view.errorCode = view.status;
        } else if (view.status == "error" || view.status == "cancelled") {
            view.semanticOk = false;
            if (view.errorCode.empty()) view.errorCode = view.status;
        } else {
            // 未知 CUA 状态 fail-closed，不当作成功。
            view.semanticOk = false;
            if (view.errorCode.empty()) view.errorCode = "CUA_UNKNOWN_STATUS";
        }
    } catch (...) {
        return view;
    }
    return view;
}

void CLFToolExecutor::beginBatch() {
    m_batchGuard = std::make_unique<BatchProgressGuard>(m_progressOutput);
    m_batchSearchCount = m_stats.searchCount;   // 会话累计为基底
    m_batchReadCount   = m_stats.readCount;
    m_batchProgressReads = 0;
    m_batchProgressEdits = 0;
    m_batchDetailLines.clear();
}

void CLFToolExecutor::finishBatch(int totalCalls) {
    // ---- 提交进度总结（P1-2: 增强——总工具数 + search 计数，数据为批次累计） ----
    if (m_progressOutput && m_labels && m_thinkingSec) {
        int elapsed = m_thinkingSec->load();
        std::string summary;
        summary += "● " + m_labels->thought + " for "
                + CLF::CLFCore::formatDurationSeconds(elapsed);
        if (totalCalls > 0) {
            summary += "，" + std::to_string(totalCalls) + " 工具";
            std::string detail;
            if (m_batchProgressReads > 0)
                detail += "read " + std::to_string(m_batchProgressReads);
            if (m_batchSearchCount > 0) {
                if (!detail.empty()) detail += " · ";
                detail += "search " + std::to_string(m_batchSearchCount);
            }
            if (m_batchProgressEdits > 0) {
                if (!detail.empty()) detail += " · ";
                detail += "edited " + std::to_string(m_batchProgressEdits);
            }
            if (!detail.empty())
                summary += " (" + detail + ")";
        }
        // P2-4: usage 缺失（totalTokens==0）时字段省略——不估猜
        // 2026-09-20：本轮实际使用 + 会话累计双数展示（用户方案 A 定案——
        // "本轮"回答"这个回合花了多少"，"累计"保留会话总计口径）
        if (m_stats.totalTokens > 0) {
            summary += " · 本轮 " + formatTokenCount(m_stats.turnTokens) + " tok";
            summary += " · 累计 " + formatTokenCount(m_stats.totalTokens) + " tok";
        }
        // 2026-09-20：详情行直显（替代失效的 "(ctrl+t to expand)" 提示——
        // Ctrl+T 已改作切换思考过程）；单批上限 3 行防长回合刷屏
        static constexpr int kMaxDetailLines = 3;
        for (size_t i = 0; i < m_batchDetailLines.size()
                        && i < static_cast<size_t>(kMaxDetailLines); ++i)
            summary += "\n" + m_batchDetailLines[i];
        if (m_batchDetailLines.size() > static_cast<size_t>(kMaxDetailLines))
            summary += "\n  ↳ … 还有 "
                    + std::to_string(m_batchDetailLines.size() - kMaxDetailLines)
                    + " 个工具";
        m_batchGuard->commit("\n " + summary + "\n");
    }
    m_batchGuard.reset();

    m_stats.searchCount = m_batchSearchCount;
    m_stats.readCount   = m_batchReadCount;
    m_stats.totalCalls  = totalCalls;
}

// prepare — 串行闸门（调度线程逐个串行执行；确认/预览/守卫全在此——
// 弹确认时后续调用不启动，用户定调安全优先）
CLFToolExecutor::PrepareOutcome CLFToolExecutor::prepare(
    const CLFToolCall& call, PreparedCall& pc) {
    PrepareOutcome out;

    // 中断检查（§3.5 检查点：fillPool 启动前 + prepare 内）
    if (isInterrupted()) {
        // 分册 4：中断行移除直调（准死代码——fillPool 前置检查拦截；
        // 回合中断观感由 Interrupted 事件渲染覆盖）
        out.kind = PrepareOutcome::Kind::Aborted;
        return out;
    }

    pc.keyParam = call.m_name.rfind("computer_", 0) == 0
                      ? safeComputerUseKeyParam(call.m_name, call.m_arguments)
                      : extractKeyParam(call.m_arguments);
    std::string header = "● " + call.m_name;
    if (!pc.keyParam.empty()) {
        header += "(" + pc.keyParam + ")";
    }

    // B1：工具查找前置（能力标签判定需 it；语义微调——不存在的工具不再计入统计，
    // 原名字匹配在查找前会误计幻觉工具名，B1 定案记录）
    auto it = std::find_if(m_tools.begin(), m_tools.end(),
        [&](const CLFTool& t) { return t.m_name == call.m_name; });

    if (it == m_tools.end()) {
        // 分册 4：ToolStarted 事件化发射（not_found 也发——E1 配对纪律；
        // showHeader=false——header 行不显示，与现状一致：unknown 前无 header）
        emitToolStarted(call, pc.keyParam, false);
        out.kind = PrepareOutcome::Kind::Fallback;
        out.fallback.m_toolCallId = call.m_id;
        out.fallback.m_name = call.m_name;
        out.fallback.m_content = std::string("Tool not found: ") + call.m_name;
        out.errorKind = "not_found";
        out.displayError = "  ⎿ ✗ unknown\n";
        return out;
    }

    pc.toolIndex = static_cast<size_t>(it - m_tools.begin());
    const CLFTool& tool = *it;
    pc.useProgressive = (m_labels && m_thinkingSec);
    // 分册 4：ToolStarted 事件化发射（header 条件 core 算好——非渐进 ||
    // Write 显示 header，与现状 emitContent 条件逐字一致）
    emitToolStarted(call, pc.keyParam,
                    !pc.useProgressive || tool.m_risk == CLFToolRisk::Write ||
                        tool.m_risk == CLFToolRisk::ComputerUse);

    // 统计（B1：名字匹配 → 能力标签；口径 B1-4：read 桶含 list_directory。
    // prepare 串行闸门内执行——§3.4 天然串行安全；与现状"查找成功后计数"
    // 一致：not_found 不计、blocked/denied 计入）
    if (tool.m_isSearch) ++m_batchSearchCount;
    if (tool.m_isRead)   ++m_batchReadCount;

    if (tool.m_risk == CLF::CLFCore::CLFToolRisk::ComputerUse) {
        // C-high：ComputerUse 只走专用 Manager gate；旧 CLFSecurityPolicy 已对其 fail-closed。
        std::string cuaCode;
        std::string cuaMessage;
        if (!m_cuaManager) {
            cuaCode = "CUA_DISABLED";
            cuaMessage = "computer use is not configured";
        } else {
            const auto state = m_cuaManager->state();
            if (state == CLFComputerUseState::Disabled) {
                cuaCode = "CUA_DISABLED";
                cuaMessage = "computer use is off";
            } else if (state != CLFComputerUseState::Ready) {
                const auto snapshot = m_cuaManager->snapshot();
                cuaCode = snapshot.m_reasonCode.empty() ? "CUA_NOT_READY" : snapshot.m_reasonCode;
                cuaMessage = "computer use is not ready";
            }
        }
        if (!cuaCode.empty()) {
            out.kind = PrepareOutcome::Kind::Fallback;
            out.fallback.m_toolCallId = call.m_id;
            out.fallback.m_name = call.m_name;
            out.fallback.m_content = nlohmann::json{{"cua", true}, {"status", "error"},
                                                     {"error_code", cuaCode}, {"error", cuaMessage}}.dump();
            out.errorKind = "permission";
            out.displayError = "  ⎿ ✗ " + cuaCode + "\n";
            return out;
        }
        pc.isCuaTool = true;
        const std::string action = call.m_name.substr(9);
        if (action == "click" || action == "scroll" || action == "type_text" || action == "press_key") {
            const auto argumentError = [&](const std::string& message) {
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = nlohmann::json{{"cua", true}, {"status", "error"},
                    {"error_code", "CUA_INPUT_UNSUPPORTED"}, {"error", message}}.dump();
                out.errorKind = "cua";
                out.displayError = "  ⎿ ✗ CUA_INPUT_UNSUPPORTED\n";
                return out;
            };
            nlohmann::json args;
            std::string windowToken;
            try {
                args = nlohmann::json::parse(call.m_arguments);
                if (!args.is_object() || !args.contains("window_id") || !args["window_id"].is_string())
                    return argumentError("window_id string required");
                windowToken = args["window_id"].get<std::string>();
                args.erase("window_id");
            } catch (...) {
                return argumentError("invalid arguments JSON");
            }
            const auto responseId = m_cuaManager->observation().m_boundResponseId;
            auto attempt = m_cuaManager->prepareInputAttempt(action, windowToken, args, responseId);
            if (!attempt) return argumentError("attempt could not be prepared");
            if (!attempt->ready()) {
                const auto denied = attempt->execute();
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = denied.m_json.dump();
                out.errorKind = "cua";
                out.displayError = "  ⎿ ✗ " +
                    (denied.m_errorCode.empty() ? action : denied.m_errorCode) + "\n";
                return out;
            }
            if (m_cuaAttemptObserver) m_cuaAttemptObserver(attempt);
            pc.m_cuaAttempt = std::move(attempt);
        } else if (action == "screenshot") {
            const auto argumentError = [&](const std::string& message) {
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = nlohmann::json{{"cua", true}, {"status", "error"},
                    {"error_code", "CUA_INPUT_UNSUPPORTED"}, {"error", message}}.dump();
                out.errorKind = "cua";
                out.displayError = "  ⎿ ✗ CUA_INPUT_UNSUPPORTED\n";
                return out;
            };
            std::string windowToken;
            try {
                const auto args = nlohmann::json::parse(call.m_arguments);
                if (!args.is_object() || args.size() != 1u || !args.contains("window_id") ||
                    !args["window_id"].is_string())
                    return argumentError("computer_screenshot requires only window_id");
                windowToken = args["window_id"].get<std::string>();
            } catch (...) {
                return argumentError("invalid arguments JSON");
            }
            auto attempt = m_cuaManager->prepareScreenshotAttempt(windowToken);
            if (!attempt) return argumentError("attempt could not be prepared");
            if (!attempt->ready()) {
                const auto denied = attempt->execute();
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = denied.m_json.dump();
                out.errorKind = "cua";
                out.displayError = "  ⎿ ✗ " +
                    (denied.m_errorCode.empty() ? action : denied.m_errorCode) + "\n";
                return out;
            }
            if (m_cuaAttemptObserver) m_cuaAttemptObserver(attempt);
            pc.m_cuaAttempt = std::move(attempt);
        }
    } else {
    // 安全策略检查
    bool needConfirm = false;
    if (!m_securityPolicy.isAllowed(tool.m_risk, needConfirm)) {
        out.kind = PrepareOutcome::Kind::Fallback;
        out.fallback.m_toolCallId = call.m_id;
        out.fallback.m_name = call.m_name;
        out.fallback.m_content = std::string("[Blocked by security policy (mode: ")
                         + m_securityPolicy.getModeName()
                         + ")] 当前模式禁止执行该操作。";
        out.errorKind = "permission";
        out.displayError = "  ⎿ ✗ blocked\n";
        return out;
    }

    // S2-2: 危险命令强制确认——**不受安全模式影响**，Auto 模式同样拦截。
    // 定位为提示层（模型可绕过），仅降低误操作概率，不替代上面的模式管控。
    // B1：名字匹配 → m_risk == Command（确认触发仍由 policy 按内容判定，B1-1 定案）
    if (tool.m_risk == CLFToolRisk::Command) {
        std::string cmdText;
        try {
            auto argJson = nlohmann::json::parse(call.m_arguments);
            cmdText = argJson.value("command", "");
        } catch (...) {
            cmdText = call.m_arguments;  // 解析失败则按原文匹配，宁可多确认
        }
        if (m_securityPolicy.isDangerousCommand(cmdText)) {
            needConfirm = true;
            // 分册 4：⚠ 行事件化（随 ToolFinished——渲染序 ⚠ → ✗/✓）
            out.warningText = "  ⎿ ⚠ 命中危险命令模式，需确认\n";
            pc.warnings.push_back(CLF::CLFTypes::CLFToolWarning{
                "dangerous_command", "⚠ 命中危险命令模式，需确认", true});
        }
    }

    // S2-5: web_fetch 工具本身按 Read 级注册（GET/HEAD 本质是读取），
    // 但 POST 有远端副作用——此处动态升级为强制确认，即使 Auto 模式。
    // B1-2 定案：入口识别保留名字匹配（识别"这个特定工具"的运行时参数
    // 升级逻辑，非分类语义；升级判定本身是参数驱动，不静态打标）
    if (tool.m_name == "web_fetch") {
        try {
            auto argJson = nlohmann::json::parse(call.m_arguments);
            std::string method = argJson.value("method", "GET");
            std::transform(method.begin(), method.end(), method.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            if (method == "POST") {
                needConfirm = true;
                out.warningText = "  ⎿ ⚠ POST 请求有远端副作用，需确认\n";
                pc.warnings.push_back(CLF::CLFTypes::CLFToolWarning{
                    "web_post_side_effect", "⚠ POST 请求有远端副作用，需确认", true});
            }
        } catch (...) {
            // 参数解析失败：按默认 GET 处理，不额外升级
        }
    }

    // ================================================================
    // Write 工具的 diff 预览 + 确认流程（设计 §2.1 Step 1–7）
    // ================================================================
    // B1：名字匹配 → m_risk == Write（diff 预览触发）
    pc.isWriteTool = (tool.m_risk == CLFToolRisk::Write);

    if (pc.isWriteTool) {
        // --- Step 1: prepareWritePreview ---
        WritePreview preview = prepareWritePreview(m_fileService, call);

        // --- Step 1.5: valid 检查 ---
        if (!preview.valid) {
            out.kind = PrepareOutcome::Kind::Fallback;
            out.fallback.m_toolCallId = call.m_id;
            out.fallback.m_name = call.m_name;
            out.fallback.m_content = preview.errorMsg;
            out.errorKind = "";
            out.displayError = "  ⎿ ✗ " + preview.errorMsg + "\n";
            return out;
        }

        // --- Step 2: 超限阻断（仅需确认模式）---
        if (preview.diffStats.truncated && needConfirm) {
            out.kind = PrepareOutcome::Kind::Fallback;
            out.fallback.m_toolCallId = call.m_id;
            out.fallback.m_name = call.m_name;
            out.fallback.m_content = "File too large to preview diff. "
                               "Use Auto mode.";
            out.errorKind = "";
            out.displayError = "  ⎿ ✗ File too large to preview diff. "
                               "Use Auto mode.\n";
            return out;
        }

        // 预览摘要抄入 pc（finalize 的 diff 行显示 + DiffPreview 事件用）
        pc.previewFilePath = preview.filePath;
        pc.previewOperation = preview.existed ? "update" : "create";
        pc.previewHasDiffLines = !preview.diffLines.empty();
        pc.previewDiffTruncated = preview.diffStats.truncated;
        pc.previewAdded = preview.diffStats.added;
        pc.previewRemoved = preview.diffStats.removed;
        pc.previewHunks = preview.diffStats.hunks;

        // --- Step 3: 渲染 diff 预览（分册 4 事件化：行列表 → DiffPreview） ---
        pc.previewDiffLines = buildDiffLines(preview);
        pc.previewFullDiffLines = buildDiffLines(preview, 0);
        emitDiffPreview(pc);

        // --- Step 4: 模式分流 ---
        if (needConfirm && (m_confirmCallback || (m_consentManager && m_consentManager->hasUiPrompter()))) {
            std::string prompt = "工具 [" + call.m_name + "] 将修改文件: "
                               + preview.filePath;
            bool allowed = false;
            if (m_consentManager && m_consentManager->hasUiPrompter()) {
                const CLFInteractionChoice choice = m_consentManager->requestPermission(
                    {call.m_name == "edit_file" ? "file.edit" : "file.write", "", prompt});
                allowed = choice == CLFInteractionChoice::AllowOnce ||
                          choice == CLFInteractionChoice::AllowSession;
            } else {
                allowed = m_confirmCallback(prompt);
            }
            if (!allowed) {
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = "[Denied by user] 用户拒绝了该操作。";
                out.errorKind = "permission";
                out.displayError = "  ⎿ ✗ denied\n";
                // 中断检查留给调度器下一轮 fillPool（denied 结果照常提交，
                // 剩余由调度器补"未执行"——与现状 denied+中断路径等价）
                return out;
            }
        }

        // --- Step 5: TOCTOU 校验（C1：经 ICLFFileService::getFileInfo）---
        {
            auto current = m_fileService->getFileInfo(preview.filePath.c_str());
            if ((preview.oldSnapshot.mtime != 0 && current.mtime != 0 &&
                 current.mtime != preview.oldSnapshot.mtime) ||
                (preview.oldSnapshot.size != 0 && current.size != 0 &&
                 current.size != preview.oldSnapshot.size)) {
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = "File modified after preview. Please review again.";
                out.errorKind = "";
                out.displayError = "  ⎿ ✗ File modified after preview. Please review again.\n";
                return out;
            }
        }
    } else {
        // 非 Write 类工具（execute_command 等 Command risk）的确认检查
        if (needConfirm && (m_confirmCallback || (m_consentManager && m_consentManager->hasUiPrompter()))) {
            std::string prompt = "工具 [" + call.m_name + "] 需要执行高风险操作。\n"
                               + "参数: " + call.m_arguments;
            bool allowed = false;
            if (m_consentManager && m_consentManager->hasUiPrompter()) {
                std::string actionType = "legacy." + call.m_name;
                if (tool.m_risk == CLFToolRisk::Command) {
                    bool dangerous = false;
                    try {
                        const auto args = nlohmann::json::parse(call.m_arguments);
                        dangerous = m_securityPolicy.isDangerousCommand(args.value("command", ""));
                    } catch (...) {
                        dangerous = m_securityPolicy.isDangerousCommand(call.m_arguments);
                    }
                    if (dangerous) actionType = "command.dangerous";
                    else if (call.m_name == "run_command_background") actionType = "command.background";
                    else actionType = "command.execute";
                } else if (call.m_name == "web_fetch") {
                    actionType = "web_fetch.post";
                }
                const CLFInteractionChoice choice = m_consentManager->requestPermission({actionType, "", prompt});
                allowed = choice == CLFInteractionChoice::AllowOnce ||
                          choice == CLFInteractionChoice::AllowSession;
            } else {
                allowed = m_confirmCallback(prompt);
            }
            if (!allowed) {
                out.kind = PrepareOutcome::Kind::Fallback;
                out.fallback.m_toolCallId = call.m_id;
                out.fallback.m_name = call.m_name;
                out.fallback.m_content = "[Denied by user] 用户拒绝了该操作。";
                out.errorKind = "permission";
                out.displayError = "  ⎿ ✗ denied\n";
                return out;
            }
        }
    }
    } // else: 非 ComputerUse 旧策略/危险命令/web_fetch/确认链路

    // P0-4: 执行中单行进度（动画帧由 Renderer 附加）——读类工具执行期可见。
    // 并行时多工具先后 showProgress → 单行覆盖先行（用户拍板：最后启动者
    // 显示——设计 §六 验收 4）
    if (m_progressOutput && (m_labels && m_thinkingSec) && !pc.isWriteTool) {
        std::string toolLine = "  ⎿ " + call.m_name
                             + (pc.keyParam.empty() ? "" : "(" + pc.keyParam + ")");
        m_progressOutput->showProgress({toolLine});
    }

    out.kind = PrepareOutcome::Kind::Ready;
    return out;
}

// run — 唯一并发段（§3.3 dispatch）：handler 调用 + 异常捕获 + 失败
// 判定。零 UI 输出、零事件、零统计（日志经 CLFLogger 互斥安全）。
// ok 判定在 run 内完成（formatToolResult 纯函数）——settle 时失败信号
// 即对调度器可见（fail-fast 停止派发，dsh §8）；finalize 复用不再重判
CLFToolExecutor::RunOutcome CLFToolExecutor::run(
    const CLFToolCall& call, const PreparedCall& pc) {
    RunOutcome out;
    out.result.m_toolCallId = call.m_id;
    out.result.m_name       = call.m_name;
    const CLFTool& tool = m_tools[pc.toolIndex];
    const auto handlerStart = std::chrono::steady_clock::now();
    try {
        CLFLogger::instance().info(
            "[ToolExec] executing: " + call.m_name
            + (pc.keyParam.empty() ? "" : "(" + pc.keyParam + ")"));
        if (pc.m_cuaAttempt) {
            // prepare 期已授权并 Close 观察；run 期仅执行一次性 Attempt（可被 F12/cancel 取消）。
            const auto attemptResult = pc.m_cuaAttempt->execute();
            auto attemptJson = attemptResult.m_json.is_object() ? attemptResult.m_json : nlohmann::json::object();
            if (attemptResult.m_ok && call.m_name == "computer_screenshot" && m_cuaManager &&
                attemptJson.value("status", "") == "captured") {
                const auto obs = m_cuaManager->observation();
                if (obs.m_state == CLFComputerUseObservationState::Captured) {
                    attemptJson["images"] = nlohmann::json::array({{
                        {"path", obs.m_pngPath}, {"mime", "image/png"}, {"size", obs.m_pngSizeBytes},
                        {"generation", m_cuaManager->snapshot().m_generation},
                        {"captureSeq", obs.m_captureSeq}}});
                }
            }
            out.result.m_content = attemptJson.dump();
        } else {
            out.result.m_content = tool.m_handler(call.m_arguments);
        }
        // A5-concludesTurn：仅 handler 成功路径复制静态声明（失败分支
        // 保持 false——工具失败不应提前结束回合，设计 §四 T2）
        out.result.m_concludesTurn = tool.m_concludesTurn;

        // 多模态 v2.4 §4.3：handler 返回后、formatToolResult 前抽取并剥离
        // images；门禁回调默认空=不允许（fail-closed）。仅在通过门禁时附图，
        // 否则纯文本软降落（工具仍 success=true）。
        std::vector<CLFImageRef> images;
        if ((!pc.m_cuaAttempt || call.m_name == "computer_screenshot") &&
            extractAndStripImages(call.m_name, out.result.m_content, images) &&
            !images.empty()) {
            const bool allowed = m_imageInputAllowed && m_imageInputAllowed();
            if (!allowed) {
                images.clear();
                appendImageGateNotice(
                    out.result.m_content,
                    "[图片已跳过: 图片输入未开启或当前模型不支持（/vision on 可开启）]");
            } else {
                out.result.m_images = std::move(images);
            }
        }
    } catch (const std::exception& e) {
        out.exceptionCaught = true;
        out.result.m_content = std::string("Tool execution error: ") + e.what();
        out.displayError = e.what();
        if (out.displayError.size() > 100)
            out.displayError = out.displayError.substr(0, 100) + "…";
        CLFLogger::instance().error(
            "[ToolExec] " + call.m_name + " failed: " + e.what());
    }

    // UI 事实：handler 实际执行耗时（单调 ms，不含确认/排队；fallback 不经 run）。
    out.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - handlerStart).count();

    // 失败判定（settle 时信号——调度器 fail-fast 依据；并发段内纯函数安全）
    if (out.exceptionCaught) {
        out.ok = false;
        out.resultText = out.displayError;
    } else {
        auto rd = formatToolResult(out.result.m_content);
        out.ok = rd.ok;
        out.resultText = rd.text;
        out.resultLines = rd.lines;
        out.resultChars = rd.chars;
        if (pc.isCuaTool) {
            const auto cuaView = classifyComputerUseResult(out.result.m_content);
            if (!cuaView.status.empty()) {
                out.ok = cuaView.semanticOk;
                if (cuaView.semanticOk) {
                    out.resultText = cuaView.needsReverify
                        ? "dispatched_unverified（已派发，待重新截图确认）"
                        : cuaView.status;
                } else {
                    out.resultText = cuaView.errorCode;
                }
            }
        }
    }
    return out;
}

// ============================================================================
// UI 视图领域事实（设计 v1.2 §13.1）：核心 outcome/failureKind/duration/exit code
// 仅追加字段；工具专属统计/Diff 事实在后续批次补齐（当前 m_factsComplete=false）。
// ============================================================================
namespace {

// UI安全目标摘要：把模型给的短标量压为单行并限长；不把原始JSON/多行正文带进
// 主显示区标题。描述等字段仍是模型输入（不可信数据），View层还会再净化。
std::string compactInvocationScalar(const std::string& raw, std::size_t maxBytes = 55) {
    std::string out;
    bool pendingSpace = false;
    for (unsigned char ch : raw) {
        if (ch <= 0x20 || ch == 0x7f) {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace && out.size() < maxBytes) out.push_back(' ');
        pendingSpace = false;
        out.push_back(static_cast<char>(ch));
    }
    if (out.size() > maxBytes) out = CLFTextUtil::utf8SafeHead(out, maxBytes, "...");
    return out;
}

std::string makeInvocationSafeTarget(const CLFToolCall& call, const std::string& keyParam,
                                     bool isCua) {
    if (isCua) return keyParam;   // 已有CUA专用安全摘要
    if (call.m_name == "todo_write" || call.m_name == "compress_context") return std::string();
    try {
        const auto args = nlohmann::json::parse(call.m_arguments);
        if (!args.is_object()) return std::string();
        if (call.m_name == "subagent") {
            // 子代理只显示模型给的短标签(description)，绝不把prompt正文带入标题。
            const auto it = args.find("description");
            if (it == args.end() || !it->is_string()) return std::string();
            return compactInvocationScalar(it->get<std::string>());
        }
        // 通用回退若只是整段JSON，不把'{'/'['原样搬到主显示区；仅挑安全语义的
        // 单标量，无合适标量就只显示工具名。
        const auto first = keyParam.find_first_not_of(" \t\r\n");
        // 只有keyParam本身来自整段args回退时才是raw JSON；命令正文碰巧以'{'
        // 开头（脚本块）时call.m_arguments不是以该keyParam开头，仍保留命令摘要。
        bool keyFromRawArgs = call.m_arguments == keyParam;
        if (!keyFromRawArgs && keyParam.size() > 3
            && keyParam.compare(keyParam.size() - 3, 3, "...") == 0) {
            // 超长回退是 utf8SafeHead(原args,57,"...")，可能截在UTF-8中间；核对
            // 去掉省略号后的原文前缀，而不是要求含"..."的整串仍是args前缀。
            keyFromRawArgs = call.m_arguments.rfind(keyParam.substr(0, keyParam.size() - 3), 0) == 0;
        }
        const bool looksRawJson = first != std::string::npos
            && (keyParam[first] == '{' || keyParam[first] == '[')
            && keyFromRawArgs;
        if (looksRawJson) {
            static const char* const kSafeKeys[] = {
                "description", "title", "question", "file_path", "query", "target", "name"
            };
            for (const char* key : kSafeKeys) {
                const auto it = args.find(key);
                if (it != args.end() && it->is_string()) {
                    const std::string value = compactInvocationScalar(it->get<std::string>());
                    if (!value.empty()) return value;
                }
            }
            return std::string();
        }
    } catch (...) {
        // 参数不是JSON：沿用已有keyParam（旧路径/兼容）；subagent等显式工具不冒险。
        if (call.m_name == "subagent") return std::string();
    }
    return keyParam;
}

// 详细/verbose安全输入（仅明示审计层显示）：先覆盖execute_command完整命令，
// 再补几个只读工具的关键选择范围；不含write/edit正文、subagent prompt、web_fetch
// headers/body、CUA原文。总长限2KiB UTF8安全，超限有明示标记；非法参数返回空。
std::string buildSafeInvocationInput(const CLFToolCall& call) {
    try {
        const auto args = nlohmann::json::parse(call.m_arguments);
        if (!args.is_object()) return std::string();
        std::string text;
        if (call.m_name == "execute_command") {
            if (args.contains("command") && args["command"].is_string())
                text = args["command"].get<std::string>();
        } else if (call.m_name == "run_command_background") {
            // 后台命令与execute_command同类：Ctrl+O/verbose按需显示完整安全command，
            // 可选cwd；仍受总2KiB UTF8安全截断，不改后台运行/通知语义。
            if (args.contains("command") && args["command"].is_string())
                text = args["command"].get<std::string>();
            if (args.contains("cwd") && args["cwd"].is_string()
                && !args["cwd"].get<std::string>().empty()) {
                if (!text.empty()) text += '\n';
                text += "cwd: " + args["cwd"].get<std::string>();
            }
        } else if (call.m_name == "search_content") {
            auto add = [&text](const std::string& label, const std::string& value) {
                if (value.empty()) return;
                if (!text.empty()) text += '\n';
                text += label + value;
            };
            if (args.contains("pattern") && args["pattern"].is_string())
                add("pattern: ", args["pattern"].get<std::string>());
            if (args.contains("directory") && args["directory"].is_string())
                add("directory: ", args["directory"].get<std::string>());
            if (args.contains("fileTypes") && args["fileTypes"].is_string())
                add("fileTypes: ", args["fileTypes"].get<std::string>());
        } else if (call.m_name == "read_file") {
            if (args.contains("path") && args["path"].is_string()) {
                text = args["path"].get<std::string>();
                if (args.contains("offset") && args["offset"].is_number_integer())
                    text += "\noffset: " + std::to_string(args["offset"].get<long long>());
                if (args.contains("limit") && args["limit"].is_number_integer())
                    text += "\nlimit: " + std::to_string(args["limit"].get<long long>());
            }
        } else if (call.m_name == "list_directory") {
            if (args.contains("path") && args["path"].is_string())
                text = "path: " + args["path"].get<std::string>();
        } else if (call.m_name == "web_fetch") {
            if (args.contains("url") && args["url"].is_string()) {
                const std::string url = args["url"].get<std::string>();
                if (!url.empty()) {
                    std::string method = args.value("method", std::string("GET"));
                    std::transform(method.begin(), method.end(), method.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    if (method.empty()) method = "GET";
                    text = method + " " + url;
                    // headers/body不显示（可能含凭据/敏感载荷）；显式提示有隐藏字段，
                    // 不把该行冒充完整请求内容。
                    const bool hasHeaders = args.contains("headers") && args["headers"].is_object()
                        && !args["headers"].empty();
                    const bool hasBody = args.contains("body") && args["body"].is_string()
                        && !args["body"].get<std::string>().empty();
                    if (hasHeaders || hasBody)
                        text += "\n（headers/body 不在详情中显示）";
                }
            }
        } else if (call.m_name == "echo") {
            if (args.contains("message") && args["message"].is_string())
                text = "message: " + args["message"].get<std::string>();
        }
        if (text.empty()) return std::string();
        return text.size() <= 2048u
            ? text : CLFTextUtil::utf8SafeHead(text, 2048u, "\n…（输入过长已截断）");
    } catch (...) {
        return std::string();   // 非法参数不构造“安全输入”
    }
}

CLF::CLFTypes::CLFToolInvocationMeta makeInvocationMeta(
    const CLFToolCall& call, const std::string& keyParam, bool isCua) {
    CLF::CLFTypes::CLFToolInvocationMeta m;
    m.m_safeName = call.m_name;
    m.m_safeTarget = makeInvocationSafeTarget(call, keyParam, isCua);
    m.m_redacted = isCua;          // CUA 原始参数/type_text/窗口消息绝不进新视图
    m.m_detailAllowed = !isCua;    // 普通工具详情权限携带安全输入
    if (!isCua) m.m_safeInput = buildSafeInvocationInput(call);
    return m;
}

CLF::CLFTypes::CLFToolOutcomeMeta buildFallbackOutcomeMeta(
    const std::string& errorKind, const std::string& resultContent) {
    using namespace CLF::CLFTypes;
    CLFToolOutcomeMeta m;
    m.m_outcome = CLFToolOutcome::Failure;
    m.m_failureKind = CLFToolFailureKind::Validation;
    m.m_durationMs = -1;           // fallback 未执行 handler
    m.m_factsComplete = false;
    m.m_notExecuted = true;
    m.m_blocked = false;
    if (errorKind == "permission") {
        m.m_failureKind = CLFToolFailureKind::PermissionDenied;
        m.m_errorCode = "permission_denied";
        m.m_blocked = true;
    } else if (errorKind == "not_found") {
        m.m_failureKind = CLFToolFailureKind::Unknown;
        m.m_errorCode = "tool_not_found";
    } else if (errorKind == "cua") {
        m.m_failureKind = CLFToolFailureKind::Validation;
        m.m_errorCode = "cua_precheck_failed";
        m.m_blocked = true;
    } else {
        m.m_failureKind = CLFToolFailureKind::Validation;
        m.m_errorCode = "validation_failed";
    }
    m.m_reason = resultContent;    // 可显示原因（空则由渲染缺省）
    return m;
}

// §13.1 行数口径：CRLF/CR 统一视为换行；只数非空行（空行/尾随空行不计）。
int countNonEmptyTextLines(const std::string& text) {
    int count = 0;
    bool lineHasContent = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
            if (lineHasContent) ++count;
            lineHasContent = false;
        } else if (c == '\n') {
            if (lineHasContent) ++count;
            lineHasContent = false;
        } else {
            lineHasContent = true;
        }
    }
    if (lineHasContent) ++count;
    return count;
}

CLF::CLFTypes::CLFToolOutcomeMeta buildHandlerOutcomeMeta(
    const CLFToolExecutor::RunOutcome& raw,
    const CLFToolExecutor::CuaResultView& cuaView,
    bool cuaHasStatus,
    const std::string& resultContent,
    const std::string& toolName) {
    using namespace CLF::CLFTypes;
    CLFToolOutcomeMeta m;
    m.m_durationMs = raw.durationMs;
    m.m_factsComplete = false;     // 工具专属统计尚未填充：不声称事实完整

    if (cuaHasStatus) {
        m.m_cuaStatus = cuaView.status;
        m.m_failureKind = CLFToolFailureKind::None;
        if (cuaView.status == "ok" || cuaView.status == "captured") {
            m.m_outcome = CLFToolOutcome::Success;
        } else if (cuaView.status == "dispatched_unverified") {
            m.m_outcome = CLFToolOutcome::DispatchedUnverified;
        } else if (cuaView.status == "partial") {
            m.m_outcome = CLFToolOutcome::Partial;
        } else if (cuaView.status == "uncertain") {
            m.m_outcome = CLFToolOutcome::Uncertain;
        } else if (cuaView.status == "cancelled") {
            m.m_outcome = CLFToolOutcome::Cancelled;
            m.m_failureKind = CLFToolFailureKind::Cancelled;
            m.m_errorCode = cuaView.errorCode.empty() ? "cancelled" : cuaView.errorCode;
            m.m_reason = raw.resultText;
        } else {   // error 或未知 CUA 状态（fail-closed）
            m.m_outcome = CLFToolOutcome::Failure;
            m.m_failureKind = CLFToolFailureKind::ToolError;
            m.m_errorCode = cuaView.errorCode.empty() ? "cua_error" : cuaView.errorCode;
            m.m_reason = !raw.resultText.empty() ? raw.resultText : cuaView.errorCode;
        }
        return m;
    }

    if (raw.exceptionCaught) {
        m.m_outcome = CLFToolOutcome::Failure;
        m.m_failureKind = CLFToolFailureKind::ToolError;
        m.m_errorCode = "exception";
        m.m_reason = raw.resultText;
        return m;
    }

    bool parsed = false;
    try {
        const auto j = nlohmann::json::parse(resultContent);
        if (j.is_object()) {
            parsed = true;
            const std::string errKind = j.value("errorKind", std::string());
            const bool timedOut = j.value("timedOut", false);
            const bool interrupted = j.value("interrupted", false)
                                  || errKind == "interrupted";
            if (toolName == "execute_command") {
                if (j.contains("stdout") && j["stdout"].is_string()) {
                    m.m_stdout = j["stdout"].get<std::string>();
                    m.m_stdoutLineCount = countNonEmptyTextLines(m.m_stdout);
                }
                if (j.contains("stderr") && j["stderr"].is_string()) {
                    m.m_stderr = j["stderr"].get<std::string>();
                    m.m_stderrLineCount = countNonEmptyTextLines(m.m_stderr);
                }
            }
            const bool hasExit = j.contains("exitCode") && j["exitCode"].is_number_integer();
            const int exitCode = hasExit ? j["exitCode"].get<int>() : 0;
            bool success = raw.ok;
            if (j.contains("success") && j["success"].is_boolean()) {
                success = j["success"].get<bool>();
            } else if (hasExit) {
                success = (exitCode == 0);
            }

            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
            if (interrupted) {
                m.m_outcome = CLFToolOutcome::Cancelled;
                m.m_failureKind = CLFToolFailureKind::Cancelled;
                m.m_errorCode = "cancelled";
                m.m_reason = raw.resultText;
            } else if (timedOut || errKind == "timeout") {
                m.m_outcome = CLFToolOutcome::Failure;
                m.m_failureKind = CLFToolFailureKind::Timeout;
                m.m_errorCode = errKind.empty() ? "timeout" : errKind;
                m.m_reason = raw.resultText;
            } else if (!success) {
                m.m_outcome = CLFToolOutcome::Failure;
                if (errKind == "not_found") {
                    m.m_failureKind = CLFToolFailureKind::SpawnFailed;
                    m.m_errorCode = "not_found";
                } else if (hasExit) {
                    m.m_failureKind = CLFToolFailureKind::ProcessExit;
                    m.m_errorCode = errKind.empty() ? "non_zero_exit" : errKind;
                } else {
                    m.m_failureKind = CLFToolFailureKind::ToolError;
                    m.m_errorCode = errKind.empty() ? "tool_error" : errKind;
                }
                m.m_reason = raw.resultText;
            }
            // 仅真实进程结果带退出码：Success（含白名单 exit1 正常结果）或
            // ProcessExit 失败；取消/超时/无进程一律 nullopt，不显示“退出 N”。
            if (hasExit && (m.m_outcome == CLFToolOutcome::Success
                            || (m.m_outcome == CLFToolOutcome::Failure
                                && m.m_failureKind == CLFToolFailureKind::ProcessExit))) {
                m.m_processExitCode = exitCode;
            }
        }
    } catch (...) {
        parsed = false;
    }

    if (!parsed) {
        if (raw.ok) {
            m.m_outcome = CLFToolOutcome::Success;
            m.m_failureKind = CLFToolFailureKind::None;
        } else {
            m.m_outcome = CLFToolOutcome::Failure;
            m.m_failureKind = CLFToolFailureKind::ToolError;
            m.m_errorCode = "tool_error";
            m.m_reason = raw.resultText;
        }
    }
    return m;
}

// web_fetch 结果事实（§13.1 工具专属统计）：只读取 handler 已返回 JSON 的
// 状态/实际已接收 body 字节/库标记的截断、二进制；不改模型可见内容，不猜最终 URL。
void enrichWebFetchFacts(CLF::CLFTypes::CLFToolOutcomeMeta& meta,
                         const std::string& resultContent) {
    if (meta.m_outcome != CLF::CLFTypes::CLFToolOutcome::Success) return;
    try {
        const auto res = nlohmann::json::parse(resultContent);
        if (!res.is_object()) return;
        if (res.contains("status") && res["status"].is_number_integer()) {
            const int st = res["status"].get<int>();
            if (st >= 0) meta.m_webHttpStatus = st;
        }
        if (res.contains("body") && res["body"].is_string()) {
            meta.m_webBody = res["body"].get<std::string>();
            meta.m_webResponseKnown = true;   // 空 body 也算已知响应正文
            meta.m_webBodyBytes = static_cast<long long>(meta.m_webBody.size());
        }
        if (res.contains("truncated") && res["truncated"].is_boolean())
            meta.m_webTruncated = res["truncated"].get<bool>();
        if (res.contains("binary") && res["binary"].is_boolean())
            meta.m_webBinary = res["binary"].get<bool>();
    } catch (...) {
        // 解析失败保持缺省，不改变工具结果/outcome。
    }
}

// read_file 实际返回行数：与 CLFTextUtil::sliceLines 的 getline 行语义一致
// （尾随换行不额外产生空行；空内容 0 行）。
int countGetlineLines(const std::string& text) {
    int count = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        ++count;
        const std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return count;
}

// §13.1 read_file 事实：从原始 args（offset/limit）+ 已返回的 content 推导实际范围，
// 不修改 handler 返回文本/模型可见内容。仅完整读取（offset<=0 && limit<=0）能
// 可靠得到 totalLineCount；局部读取 total 保持 -1（不猜）。图片结果不算行文本。
// todo_write：成功handler结果里的规范化todos数组→只读详情事实（内容仍是不可信
// 文本，View层净化）。详情最多保留50项，总数仍记totalCount供“另有N项”；失败/非
// JSON/缺todos不设置，保持未知并由原安全摘要回退。
void enrichTodoWriteFacts(CLF::CLFTypes::CLFToolOutcomeMeta& meta,
                          const std::string& resultJson) {
    using namespace CLF::CLFTypes;
    if (meta.m_outcome != CLFToolOutcome::Success) return;
    try {
        const auto res = nlohmann::json::parse(resultJson);
        if (!res.is_object() || !res.value("success", false)
            || !res.contains("todos") || !res["todos"].is_array()) return;
        std::vector<CLFTodoFactItem> items;
        for (const auto& t : res["todos"]) {
            if (!t.is_object() || !t.contains("content") || !t["content"].is_string()) continue;
            const std::string content = t["content"].get<std::string>();
            if (content.empty()) continue;
            CLFTodoFactItem item;
            item.m_content = content;
            item.m_status = (t.contains("status") && t["status"].is_string())
                ? t["status"].get<std::string>() : std::string("pending");
            if (items.size() < 50u) items.push_back(std::move(item));
        }
        meta.m_todoKnown = true;
        meta.m_todoTotalCount = static_cast<int>(res["todos"].size());
        meta.m_todoItems = std::move(items);
    } catch (...) {
    }
}

// search_content：只接受后端searchContent权威统计（handler随结果JSON追加的只读字段）；
// 不从格式化命中文本反向猜数。缺失/非法保持-1/false；countsComplete只由后端true给出。
void enrichSearchContentFacts(CLF::CLFTypes::CLFToolOutcomeMeta& meta,
                              const std::string& resultJson) {
    using namespace CLF::CLFTypes;
    if (meta.m_outcome != CLFToolOutcome::Success) return;
    try {
        const auto res = nlohmann::json::parse(resultJson);
        if (!res.is_object() || !res.value("success", false)) return;
        if (!res.contains("matchedLineCount") || !res["matchedLineCount"].is_number_integer()
            || !res.contains("matchedFileCount") || !res["matchedFileCount"].is_number_integer())
            return;
        const int lines = res["matchedLineCount"].get<int>();
        const int files = res["matchedFileCount"].get<int>();
        if (lines < 0 || files < 0) return;
        const bool complete = res.contains("countsComplete") && res["countsComplete"].is_boolean()
            && res["countsComplete"].get<bool>();
        meta.m_searchMatchedLineCount = lines;
        meta.m_searchMatchedFileCount = files;
        meta.m_searchCountsComplete = complete;
        if (res.contains("content") && res["content"].is_string()) {
            meta.m_searchContentKnown = true;
            meta.m_searchContent = res["content"].get<std::string>();
        }
    } catch (...) {
        // 非JSON/缺失字段保持未知，不改变模型结果/outcome。
    }
}

// run_command_background：仅成功启动的 handler JSON 才给结构化启动事实；
// taskId必须是handler返回的非空字符串；content只是已启动可读文本，不猜任务状态。
// 不改后台 Manager/通知，只是 ToolFinished 的 UI 元数据。
void enrichBackgroundLaunchFacts(CLF::CLFTypes::CLFToolOutcomeMeta& meta,
                                 const std::string& resultJson) {
    using namespace CLF::CLFTypes;
    if (meta.m_outcome != CLFToolOutcome::Success) return;
    try {
        const auto res = nlohmann::json::parse(resultJson);
        if (!res.is_object() || !res.value("success", false)) return;
        if (!res.contains("taskId") || !res["taskId"].is_string()) return;
        const std::string taskId = res["taskId"].get<std::string>();
        if (taskId.empty()) return;
        meta.m_bgLaunchKnown = true;
        meta.m_bgTaskId = taskId;
        if (res.contains("content") && res["content"].is_string())
            meta.m_bgContent = res["content"].get<std::string>();
    } catch (...) {
        // 非JSON/缺失字段保持未知，不改模型结果/outcome。
    }
}

// list_directory：handler 成功 JSON 的 content 是后端逐条生成的 "[DIR]/[FILE] name\n"。
// ToolExecutor 属后端域，只数已返回的条目行（不从模型文本猜）；每行恰一个实际返回项。
// handler 当前无截断上限；如未来 JSON 带 truncated=true，则只显示下界 ≥N 不冒充完整。
void enrichListDirectoryFacts(CLF::CLFTypes::CLFToolOutcomeMeta& meta,
                              const std::string& resultJson) {
    using namespace CLF::CLFTypes;
    if (meta.m_outcome != CLFToolOutcome::Success) return;
    try {
        const auto res = nlohmann::json::parse(resultJson);
        if (!res.is_object() || !res.value("success", false)
            || !res.contains("content") || !res["content"].is_string()) return;
        const std::string content = res["content"].get<std::string>();
        int count = 0;
        std::size_t pos = 0;
        while (pos < content.size()) {
            const std::size_t nl = content.find('\n', pos);
            const std::string_view line(content.data() + pos,
                (nl == std::string::npos ? content.size() : nl) - pos);
            if (line.rfind("[DIR]  ", 0) == 0 || line.rfind("[FILE] ", 0) == 0) ++count;
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        // 非空但没有任何handler约定条目前缀→不冒充0项/完整解析，保留未知。
        if (!content.empty() && count == 0) return;
        const bool truncated = res.value("truncated", false);
        meta.m_listEntryCount = count;
        meta.m_listTruncated = truncated;
        // 已完整解析实际返回的条目清单：计数本身精确；若 truncated 只作 ≥N 下界。
        meta.m_listCountsComplete = true;
        meta.m_listContentKnown = true;
        meta.m_listContent = content;   // 已返回目录明文；Ctrl+O不再显示转义raw JSON
    } catch (...) {
    }
}

void enrichReadFileFacts(CLF::CLFTypes::CLFToolOutcomeMeta& meta,
                         const std::string& argsJson,
                         const std::string& resultContent,
                         bool hasImages) {
    if (meta.m_outcome != CLF::CLFTypes::CLFToolOutcome::Success || hasImages) return;
    try {
        const auto args = nlohmann::json::parse(argsJson);
        const auto res = nlohmann::json::parse(resultContent);
        if (!args.is_object() || !res.is_object()) return;
        if (!res.contains("content") || !res["content"].is_string()) return;
        int offset = 0;
        int limit = 0;
        if (args.contains("offset") && args["offset"].is_number_integer())
            offset = args["offset"].get<int>();
        if (args.contains("limit") && args["limit"].is_number_integer())
            limit = args["limit"].get<int>();

        const std::string content = res["content"].get<std::string>();
        meta.m_readContentKnown = true;
        meta.m_readContent = content;   // 给 rich 详情分区用；不改模型可见 handler JSON
        const int returned = countGetlineLines(content);
        const int startIdx = offset > 0 ? offset : 0;
        meta.m_readReturnedLineCount = returned;
        if (returned > 0) {
            meta.m_readStartLine = startIdx + 1;
            meta.m_readEndLine = startIdx + returned;
        } else {
            meta.m_readStartLine = 0;
            meta.m_readEndLine = 0;
        }
        // 总行数仅在能可靠推得时给出：无 limit（读到 EOF）或 returned<limit
        // （在达到 limit 前已到 EOF）时可确定是 startIdx+returned；returned==limit
        // 可能还有后续行→总数未知不造（-1）。越界 offset 返回0行时同样不造总数。
        if (returned > 0 && (limit <= 0 || returned < limit)) {
            meta.m_readTotalLineCount = startIdx + returned;
        } else if (offset <= 0 && limit <= 0) {
            meta.m_readTotalLineCount = returned;
        }
        meta.m_readTruncated = meta.m_readTotalLineCount >= 0
            ? returned < meta.m_readTotalLineCount
            : offset > 0;

        const std::string path = args.value("path", std::string());
        if (!path.empty()) {
            std::error_code ec;
            const auto size = std::filesystem::file_size(std::filesystem::u8path(path), ec);
            if (!ec) meta.m_readSizeBytes = static_cast<long long>(size);
        }
    } catch (...) {
        // 事实解析失败保持缺省（-1/0/false），不改变工具结果/outcome。
    }
}

} // namespace

// finalize — 提交游标内（模型序串行）：结果格式化 + 统计/详情行 +
// ToolFinished 事件（✓/✗ 行全文 core 拼好——displayResult）。Fallback
// 结果不经 run（prepare 合成），ok 恒 true——不触发失败静默（denied/
// blocked 非 handler 失败，后续照常——现状语义）。
CLFToolExecutor::FinalizeOutcome CLFToolExecutor::finalize(
    const CLFToolCall& call, const PreparedCall& pc, RunOutcome&& raw,
    bool isFallback, const std::string& errorKind,
    const std::string& displayError, const std::string& warningText) {
    FinalizeOutcome out;
    out.result = std::move(raw.result);
    const CLF::CLFTypes::CLFToolInvocationMeta invocationMeta =
        makeInvocationMeta(call, pc.keyParam, pc.isCuaTool);

    if (isFallback) {
        // 分册 4：✗ 行全文随事件（prepare 拼好——displayError）；渲染序
        // ⚠ → ✗ 由适配器按字段序直显
        CLF::CLFTypes::CLFToolOutcomeMeta fallbackMeta =
            buildFallbackOutcomeMeta(errorKind, out.result.m_content);
        fallbackMeta.m_warnings = pc.warnings;
        emitToolFinished(out.result, false, errorKind, "", displayError,
                         warningText, call.m_arguments, &fallbackMeta, &invocationMeta);
    } else {
        const CLFTool& tool = m_tools[pc.toolIndex];
        // ok/展示文本已在 run 内判定（settle 时信号——调度器 fail-fast）
        const bool toolOk = raw.ok;
        const std::string& toolResultText = raw.resultText;
        CLFLogger::instance().info(
            "[ToolExec] " + call.m_name + " done, ok=" + (toolOk ? "true" : "false")
            + ", result=" + std::to_string(out.result.m_content.size()) + " chars");
        out.ok = toolOk;

        // 分册 4：✓/✗ 行全文 core 拼好（原 emitContent 段逐字搬移——
        // displayResult；空 = 不显示（渐进读工具成功仅进度条））。
        // F10: 失败（!toolOk）也必须进永久内容——读工具失败的可见性
        std::string displayResult;
        const auto cuaView = pc.isCuaTool ? classifyComputerUseResult(out.result.m_content)
                                          : CLFToolExecutor::CuaResultView{};
        CLF::CLFTypes::CLFToolOutcomeMeta outcomeMeta =
            buildHandlerOutcomeMeta(raw, cuaView,
                                    pc.isCuaTool && !cuaView.status.empty(),
                                    out.result.m_content, call.m_name);
        outcomeMeta.m_warnings = pc.warnings;
        enrichReadFileFacts(outcomeMeta, call.m_arguments, out.result.m_content,
                            !out.result.m_images.empty());
        if (call.m_name == "web_fetch") {
            enrichWebFetchFacts(outcomeMeta, out.result.m_content);
        }
        if (call.m_name == "run_command_background" && toolOk) {
            enrichBackgroundLaunchFacts(outcomeMeta, out.result.m_content);
        }
        if (call.m_name == "list_directory" && toolOk) {
            enrichListDirectoryFacts(outcomeMeta, out.result.m_content);
        }
        if (call.m_name == "search_content" && toolOk) {
            enrichSearchContentFacts(outcomeMeta, out.result.m_content);
        }
        if (call.m_name == "todo_write" && toolOk) {
            enrichTodoWriteFacts(outcomeMeta, out.result.m_content);
        }
        // 写操作 diff 事实：仅成功且 prepare 已产生预览时复制后端统计/安全文本行；
        // 截断的预览只保留已截断标记，不用于精确完整摘要。无预览时保持 -1/空。
        if (toolOk && pc.isWriteTool && !pc.previewOperation.empty()) {
            // §13.1 写操作事实：create（目标原不存在）/update（已存在文件）。
            // 无文本 diff 的合法写（新建空文件/写回同内容）也有真实零统计，不再保持 -1。
            outcomeMeta.m_operation = pc.previewOperation;
            outcomeMeta.m_path = pc.previewFilePath;
            outcomeMeta.m_diffAdded = pc.previewAdded;
            outcomeMeta.m_diffRemoved = pc.previewRemoved;
            outcomeMeta.m_diffHunks = pc.previewHunks;
            outcomeMeta.m_diffTruncated = pc.previewDiffTruncated;
            // 即使 diff 因>3000源行/>500KB 直接跳过（previewHasDiffLines=false），
            // buildDiffLines 仍会产出「后端截断原因」摘要行；保留它供详情显示原因。
            if (pc.previewHasDiffLines || !pc.previewDiffLines.empty()) {
                outcomeMeta.m_diffLines.reserve(pc.previewDiffLines.size());
                outcomeMeta.m_diffLineStyles.reserve(pc.previewDiffLines.size());
                for (const auto& entry : pc.previewDiffLines) {
                    outcomeMeta.m_diffLines.push_back(entry.first);
                    outcomeMeta.m_diffLineStyles.push_back(entry.second);
                }
                outcomeMeta.m_diffFullLines.reserve(pc.previewFullDiffLines.size());
                outcomeMeta.m_diffFullLineStyles.reserve(pc.previewFullDiffLines.size());
                for (const auto& entry : pc.previewFullDiffLines) {
                    outcomeMeta.m_diffFullLines.push_back(entry.first);
                    outcomeMeta.m_diffFullLineStyles.push_back(entry.second);
                }
            }
        }
        // m_factsComplete：仅当该工具的域事实按后端已知口径齐全时置真；缺失/
        // 未知/不完整条件保持 false（Projector 仍按字段可用性省略，不补造）。
        if (toolOk && outcomeMeta.m_outcome == CLF::CLFTypes::CLFToolOutcome::Success
            && !pc.isCuaTool) {
            bool factsComplete = false;
            if (call.m_name == "execute_command") {
                factsComplete = outcomeMeta.m_stdoutLineCount >= 0
                    && outcomeMeta.m_stderrLineCount >= 0;
            } else if (call.m_name == "read_file") {
                factsComplete = outcomeMeta.m_readContentKnown
                    && outcomeMeta.m_readReturnedLineCount >= 0;
            } else if (call.m_name == "search_content") {
                factsComplete = outcomeMeta.m_searchMatchedLineCount >= 0
                    && outcomeMeta.m_searchMatchedFileCount >= 0
                    && outcomeMeta.m_searchCountsComplete;
            } else if (call.m_name == "list_directory") {
                factsComplete = outcomeMeta.m_listEntryCount >= 0
                    && outcomeMeta.m_listCountsComplete && !outcomeMeta.m_listTruncated;
            } else if (call.m_name == "web_fetch") {
                factsComplete = outcomeMeta.m_webResponseKnown
                    && !outcomeMeta.m_webTruncated;
            } else if (call.m_name == "todo_write") {
                factsComplete = outcomeMeta.m_todoKnown;
            } else if (call.m_name == "write_file" || call.m_name == "edit_file") {
                factsComplete = outcomeMeta.m_diffAdded >= 0
                    && outcomeMeta.m_diffRemoved >= 0 && !outcomeMeta.m_diffTruncated;
            } else if (call.m_name == "run_command_background") {
                factsComplete = outcomeMeta.m_bgLaunchKnown;
            }
            outcomeMeta.m_factsComplete = factsComplete;
        }
        if (pc.isCuaTool && !cuaView.status.empty()) {
            const std::string tail = "(" + pc.keyParam + ")";
            if (cuaView.status == "captured") {
                displayResult = "  ✓ " + call.m_name + tail + " — captured（已捕获，等待模型实际收到图）\n";
            } else if (cuaView.semanticOk && cuaView.needsReverify) {
                displayResult = "  ⚠ " + call.m_name + tail +
                                " — dispatched_unverified（已派发，待重新截图确认）\n";
            } else if (!cuaView.semanticOk) {
                displayResult = "  ✗ " + call.m_name + tail + " — " + cuaView.errorCode + "\n";
            } else {
                displayResult = "  ✓ " + call.m_name + tail + " — " + cuaView.status + "\n";
            }
        } else if (!pc.useProgressive || pc.isWriteTool || !toolOk) {
            // 渐进模式下仅写类工具/失败走永久内容；读类工具成功仅 showProgress
            if (pc.isWriteTool && pc.previewHasDiffLines) {
                if (pc.previewAdded + pc.previewRemoved > 0 && !pc.previewDiffTruncated) {
                    displayResult =
                        "  ✓ " + call.m_name + "(" + pc.previewFilePath
                        + ") — +" + std::to_string(pc.previewAdded)
                        + " -" + std::to_string(pc.previewRemoved) + " lines"
                        + ", " + std::to_string(pc.previewHunks) + " hunk"
                        + (pc.previewHunks > 1 ? "s" : "") + "\n";
                } else if (pc.previewDiffTruncated) {
                    displayResult =
                        "  ✓ " + call.m_name + "(" + pc.previewFilePath
                        + ") — written (diff truncated)\n";
                } else {
                    displayResult =
                        "  ✓ " + call.m_name + "(" + pc.previewFilePath
                        + ") — written\n";
                }
            } else if (toolOk && toolResultText.size() <= 200) {
                displayResult = "  ✓ " + call.m_name
                    + (pc.keyParam.empty() ? "" : "(" + pc.keyParam + ")") + "\n";
            } else if (toolOk) {
                displayResult = "  ✓ " + call.m_name
                    + (pc.keyParam.empty() ? "" : "(" + pc.keyParam + ")")
                    + " — " + std::to_string(raw.resultLines) + " lines, "
                    + std::to_string(raw.resultChars) + " chars\n";
            } else {
                auto reason = toolResultText.size() > 100
                    ? toolResultText.substr(0, 100) + "…" : toolResultText;
                displayResult = "  ✗ " + call.m_name
                    + (pc.keyParam.empty() ? "" : "(" + pc.keyParam + ")")
                    + " — " + reason + " (scroll for full detail)\n";
            }
        }

        // ---- 渐进式统计（summary 数据源；执行中单行进度已在 prepare 发射） ----
        // P1-2: search 独立成桶（m_batchSearchCount 在 prepare 计数），不再重复计入 read
        if (m_labels && m_thinkingSec) {
            if (pc.isWriteTool) {
                ++m_batchProgressEdits;
            } else if (tool.m_isRead) {   // B1：名字匹配 → 能力标签
                ++m_batchProgressReads;
            }
            // 2026-09-20：详情行收集（与 summary 同条件——渐进模式才有
            // summary 行；↳ 弱化前缀，成功行仅文件名、失败行带 ✗ 原因）
            std::string dl = "  ↳ " + call.m_name
                + (pc.keyParam.empty() ? "" : "(" + pc.keyParam + ")");
            if (!toolOk) {
                dl += " — ✗ "
                    + (toolResultText.size() > 60
                        ? toolResultText.substr(0, 60) + "…" : toolResultText);
            }
            m_batchDetailLines.push_back(std::move(dl));
        }

        // ToolFinished（errorKind 为空——handler 路径的失败/成功由 ok 表达；
        // 分册 4：✓/✗ 行全文 + ⚠ 行随事件；UI facts 只追加字段）
        emitToolFinished(out.result, toolOk, "", displayResult, "", warningText,
                         call.m_arguments, &outcomeMeta, &invocationMeta);
    }

    // T3: 每次调用末刷新（设计-任务清单UI显示 §3.4）——todo_write 等状态类
    // 工具返回即重绘（原仅靠 turnTimer 1Hz 兜底，最长延迟 1 秒）。
    // finalize 在提交游标内串行——每调用一次（含 fallback，T12 语义）
    if (m_progressOutput) m_progressOutput->requestRefresh();
    return out;
}

// 分册 4：ToolStarted 事件发射（prepare 内——header 条件 core 算好）
void CLFToolExecutor::emitToolStarted(const CLFToolCall& call,
                                      const std::string& keyParam,
                                      bool showHeader) {
    if (!m_eventBus) return;
    CLF::CLFTypes::CLFAgentEvent ev;
    ev.m_type = CLF::CLFTypes::CLFEventType::ToolStarted;
    ev.m_turnId = m_currentTurnId;   // UI 块身份 (turnId,callId)；旧调用为空保持兼容
    ev.m_callId = call.m_id;
    ev.m_name = call.m_name;
    ev.m_argsPreview = keyParam;
    ev.m_showHeader = showHeader;
    ev.m_toolInvocation = makeInvocationMeta(
        call, keyParam, call.m_name.rfind("computer_", 0) == 0);
    m_eventBus->publish(ev);
}

void CLFToolExecutor::emitToolFinished(const CLFToolResult& r, bool ok,
                                       const std::string& errorKind,
                                       const std::string& displayResult,
                                       const std::string& displayError,
                                       const std::string& warningText,
                                       const std::string& arguments,
                                       const CLF::CLFTypes::CLFToolOutcomeMeta* outcomeMeta,
                                       const CLF::CLFTypes::CLFToolInvocationMeta* invocationMeta) {
    if (!m_eventBus) return;
    CLF::CLFTypes::CLFAgentEvent ev;
    ev.m_type = CLF::CLFTypes::CLFEventType::ToolFinished;
    ev.m_turnId = m_currentTurnId;   // UI 块身份 (turnId,callId)；旧调用为空保持兼容
    ev.m_callId = r.m_toolCallId;
    ev.m_name = r.m_name;
    ev.m_ok = ok;
    ev.m_summary = r.m_content;
    ev.m_errorKind = errorKind;
    ev.m_arguments = arguments;   // writer 重建 tool_calls 声明（resume 400 修根）
    ev.m_displayResult = displayResult;
    ev.m_displayError = displayError;
    ev.m_warningText = warningText;
    ev.m_images = r.m_images;   // 多模态 v2.4：ToolFinished 与落库/UI 共用引用
    if (outcomeMeta) ev.m_toolOutcome = *outcomeMeta;          // UI facts（只追加）
    if (invocationMeta) ev.m_toolInvocation = *invocationMeta; // UI 安全调用元数据
    m_eventBus->publish(ev);
}

// 分册 4：DiffPreview 事件发射（prepare Write 路径——renderDiff 直调移除后；
// 行列表 = buildDiffLines 的截断后最终条目，适配器逐条 emitStyledLine 重建）
void CLFToolExecutor::emitDiffPreview(const PreparedCall& pc) {
    if (!m_eventBus) return;
    CLF::CLFTypes::CLFAgentEvent ev;
    ev.m_type = CLF::CLFTypes::CLFEventType::DiffPreview;
    ev.m_turnId = m_currentTurnId;
    ev.m_text = pc.previewFilePath;
    ev.m_lines = pc.previewDiffLines;
    ev.m_diffAdded = pc.previewAdded;
    ev.m_diffRemoved = pc.previewRemoved;
    ev.m_diffHunks = pc.previewHunks;
    ev.m_diffTruncated = pc.previewDiffTruncated;
    m_eventBus->publish(ev);
}

// 兼容壳：串行调度（maxParallel=1）——第三批 AgentLoop 切轨前既有调用点
// 零行为变化；qa_CLFToolExecutor 串行等价回归同经此壳
std::vector<CLFToolResult> CLFToolExecutor::execute(
    const std::vector<CLFToolCall>& calls) {
    CLFToolScheduler scheduler(*this, 1);
    auto r = scheduler.schedule(calls);
    return std::move(r.m_results);
}

} // namespace CLF::CLFCore
