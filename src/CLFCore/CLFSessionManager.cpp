// CLFSessionManager.cpp — 会话文件管理实现
// 消息序列化 → 委托 CLFMessageCodec

#include "CLFCore/CLFSessionManager.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFTypes/CLFTextUtil.hpp"   // A2：localNow / utf8SafeHead

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>

namespace fs = std::filesystem;

namespace CLF::CLFCore {

namespace {

std::string timestampStr() {
    // A2：平台 ifdef → CLFTextUtil::localNow（格式零变化）
    return CLFTextUtil::localNow("%Y-%m-%d_%H-%M-%S");
}

std::string extractTitle(const std::vector<CLFMessage>& messages) {
    for (const auto& msg : messages) {
        if (msg.m_role == "user" && !msg.m_content.empty() &&
            msg.m_subtype != "subagent-notice" &&
            msg.m_subtype != "background-job-notice") {
            std::string title = msg.m_content;
            for (auto& c : title)
                if (c == '\n' || c == '\r') c = ' ';
            // UTF-8 边界安全截断（A2：回退循环 → utf8SafeHead；阈值 50 语义保留）
            if (title.size() > 50)
                title = CLFTextUtil::utf8SafeHead(title, 47, "...");
            return title;
        }
    }
    return "(empty session)";
}

// 文件名安全化：替换路径分隔符和特殊字符为下划线
std::string sanitizeFilename(const std::string& input) {
    std::string out = input;
    for (auto& c : out) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"'  || c == '<' || c == '>' || c == '|') {
            c = '_';
        }
    }
    if (out.size() > 80)
        out = CLFTextUtil::utf8SafeHead(out, 77, "...");  // A2：安全截断收敛（阈值 80 保留）
    return out;
}

// 追加一行：锁 → ios::app 打开 → 写 → flush → 关闭（每次独立打开，不缓存流对象）
// tag 仅用于日志定位（header/turn/todo_snapshot/complete/summary）
std::mutex& sessionAppendMutex() {
    static std::mutex appendMutex;
    return appendMutex;
}

bool appendLine(const std::string& jsonlPath, const std::string& line, const char* tag) {
    if (jsonlPath.empty() || line.empty()) return false;
    // jsonl 追加互斥（防御性，设计-会话追加式保存.jsonl §3.8）：
    // 当前接线全在 asyncSubmit 工作线程串行，不依赖此锁的正确性；防未来并发调用方。
    // ⚠️ 必须函数内 magic static 而非文件级对象——boost::ut 在静态析构阶段运行测试，
    // 文件级 std::mutex 跨 TU 析构顺序未定义（S2-4 项目级教训，第三次踩坑）
    std::lock_guard<std::mutex> lock(sessionAppendMutex());

    std::error_code ec;
    fs::path p = fs::u8path(jsonlPath);
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }

    std::ofstream file(fs::u8path(jsonlPath), std::ios::app | std::ios::binary);
    if (!file.is_open()) {
        CLFLogger::instance().warn("[JsonlAppend] cannot open (" + std::string(tag)
                                   + "): " + jsonlPath);
        return false;
    }
    file << line << "\n";
    file.flush();  // 立即落盘（防崩溃丢失，设计 §3.3）
    if (file.fail()) {
        CLFLogger::instance().warn("[JsonlAppend] write failed, disk full? ("
                                   + std::string(tag) + "): " + jsonlPath);
        return false;
    }
    return true;
}

// 判断文件名后缀（u8string 已按 UTF-8 输出，后缀比较不受 ANSI 代码页影响）
bool endsWithSuffix(const std::string& name, const std::string& suffix) {
    return name.size() >= suffix.size()
        && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// 读 jsonl 首行 header 的 title/savedAt（A3：list 与 loadJsonl 共用
// parseHeaderLine 单点；本 helper 收敛"读首行 + parse"样板）。
// 返回 false = 打开失败/首行不可解析（调用方自行 fallback，如 stem）
bool readHeaderInfo(const std::string& jsonlPath,
                    std::string* outTitle, std::string* outSavedAt) {
    std::ifstream file(fs::u8path(jsonlPath));
    if (!file.is_open()) return false;
    std::string firstLine;
    if (!std::getline(file, firstLine)) return false;
    try {
        CLFMessageCodec::parseHeaderLine(
            nlohmann::json::parse(firstLine), outTitle, outSavedAt);
        return true;
    } catch (...) {
        return false;
    }
}

} // anonymous namespace

// ============================================================================
// jsonl 会话文件命名/复制 helpers（2026-09-02，设计 §3.9）
// ============================================================================

std::string CLFSessionManager::timestampNow() {
    return timestampStr();
}

std::string CLFSessionManager::makeSessionId() {
    // 时间戳紧凑（去分隔符）+ 4 位随机 hex（header 自我标识；不承担关键定位职责）
    std::string compact;
    for (const char c : timestampStr()) {
        if (c != '-' && c != '_') compact += c;
    }
    char rnd[8];
    std::snprintf(rnd, sizeof(rnd), "_%04x",
                  std::random_device{}() & 0xFFFFu);
    return compact + rnd;
}

std::string CLFSessionManager::makeNewSessionPath(const std::string& dirPath,
                                                  const std::string& firstInput,
                                                  const std::string& suffix) {
    // 标题 = firstInput 首行、换行转空格、UTF-8 边界安全截断、文件名安全化
    std::string title = firstInput;
    for (auto& c : title)
        if (c == '\n' || c == '\r') c = ' ';
    if (title.size() > 50)
        title = CLFTextUtil::utf8SafeHead(title, 47, "...");  // A2：安全截断收敛（阈值 50 保留）
    title = sanitizeFilename(title);
    if (!suffix.empty()) title += suffix;

    std::error_code ec;
    fs::create_directories(fs::u8path(dirPath), ec);
    std::string finalPath = dirPath + "/" + timestampStr() + "_" + title + ".jsonl";
    // 冲突处理：同名加序号（照 save 归档模式）
    for (int n = 2; fs::exists(fs::u8path(finalPath), ec); ++n) {
        finalPath = dirPath + "/" + timestampStr() + "_" + title + "-"
                  + std::to_string(n) + ".jsonl";
    }
    return finalPath;
}

bool CLFSessionManager::copyLines(const std::string& srcPath, const std::string& dstPath) {
    // B 设计 §6.1：与 appendLine 共用同一把锁，防后台 finish 写入与续写复制交错撕裂。
    std::lock_guard<std::mutex> appendLock(sessionAppendMutex());
    // 逐行复制（resume 续写：源文件冻结快照 → 新续写文件；header 原样，session_id 延续）
    std::ifstream src(fs::u8path(srcPath), std::ios::binary);
    if (!src.is_open()) {
        CLFLogger::instance().warn("[CopyLines] cannot open source: " + srcPath);
        return false;
    }
    std::ofstream dst(fs::u8path(dstPath), std::ios::out | std::ios::app | std::ios::binary);
    if (!dst.is_open()) {
        CLFLogger::instance().warn("[CopyLines] cannot open dest: " + dstPath);
        return false;
    }
    std::string line;
    while (std::getline(src, line)) {
        dst << line << "\n";
    }
    dst.flush();
    if (dst.fail()) {
        CLFLogger::instance().warn("[CopyLines] write failed: " + dstPath);
        return false;
    }
    return true;
}

// ============================================================================
// save — 原子写入 latest.json 或归档为时间戳.json
// ============================================================================

// ⚠ 测试设施（A3，2026-09-03）：jsonl 时代生产零调用——qa 造 latest.json 供
// list/load 测试；生产写入走 append* 系列。新代码不应使用。
std::string CLFSessionManager::save(const std::vector<CLFMessage>& messages,
                                     const std::string& dirPath,
                                     bool finalize,
                                     const std::vector<std::string>& skills,
                                     const CLFSessionSummary* summary,
                                     const std::vector<CLFTodoItem>& todos) {
    std::error_code ec;
    fs::create_directories(fs::u8path(dirPath), ec);

    // === 归档模式：latest.json → 时间戳.json ===
    if (finalize) {
        std::string latestPath = dirPath + "/latest.json";
        if (!fs::exists(fs::u8path(latestPath), ec)) {
            CLFLogger::instance().debug("[Save] finalize skipped: latest.json not found");
            return "";
        }

        std::string title = extractTitle(messages);
        std::string safeTitle = sanitizeFilename(title);
        std::string finalPath = dirPath + "/" + timestampStr() + "_" + safeTitle + ".json";

        // 冲突处理：如果已存在同名文件，加序号
        for (int n = 2; fs::exists(fs::u8path(finalPath), ec); ++n) {
            finalPath = dirPath + "/" + timestampStr() + "_" + safeTitle + "-"
                      + std::to_string(n) + ".json";
        }

        CLFLogger::instance().debug("[Save] finalizing: latest.json → " + finalPath);
        fs::rename(fs::u8path(latestPath), fs::u8path(finalPath), ec);
        if (ec) {
            CLFLogger::instance().warn("[Save] finalize rename failed: " + ec.message());
            return "";
        }
        CLFLogger::instance().info("[Save] finalized: " + finalPath);
        return finalPath;
    }

    // === 覆盖模式：原子写入 latest.json ===
    std::string json = CLFMessageCodec::serialize(
        messages, timestampStr(), extractTitle(messages), skills, summary, todos);
    if (json.empty()) {
        CLFLogger::instance().warn("[Save] serialize returned empty JSON");
        return "";
    }

    std::string tmpPath   = dirPath + "/latest.tmp";
    std::string finalPath = dirPath + "/latest.json";

    CLFLogger::instance().debug("[Save] writing: " + tmpPath + ", "
                                + std::to_string(json.size()) + " bytes, "
                                + std::to_string(messages.size()) + " msgs");

    // ① 写临时文件
    {
        std::ofstream file(fs::u8path(tmpPath),
                           std::ios::out | std::ios::trunc | std::ios::binary);
        if (!file.is_open()) {
            CLFLogger::instance().warn("[Save] cannot open tmp file: " + tmpPath);
            return "";
        }
        file << json;
        file.close();
        if (file.fail()) {
            CLFLogger::instance().warn("[Save] write failed (disk full?): " + tmpPath);
            fs::remove(fs::u8path(tmpPath), ec);
            return "";
        }
    }

    // ② 原子 rename（同文件系统上保证原子性：要么旧文件在，要么新文件在，不会出现半截文件）
    CLFLogger::instance().debug("[Save] rename: " + tmpPath + " → " + finalPath);
    fs::rename(fs::u8path(tmpPath), fs::u8path(finalPath), ec);
    if (ec) {
        CLFLogger::instance().warn("[Save] rename failed: " + ec.message());
        return "";
    }

    CLFLogger::instance().info("[Save] latest.json updated: "
                               + std::to_string(messages.size()) + " msgs, "
                               + std::to_string(json.size() / 1024) + " KB");
    return finalPath;
}

// ============================================================================
// load — 加载 + 损坏保护（备份 .bak，不崩溃）
// ============================================================================

bool CLFSessionManager::load(const std::string& filePath,
                              std::vector<CLFMessage>& outMessages,
                              std::vector<std::string>* outSkills,
                              CLFSessionSummary* outSummary,
                              std::vector<CLFTodoItem>* outTodos) {
    CLFLogger::instance().debug("[Load] opening: " + filePath);

    std::ifstream file(fs::u8path(filePath));
    if (!file.is_open()) {
        CLFLogger::instance().warn("[Load] not found or cannot open: " + filePath);
        return false;
    }

    std::ostringstream oss;
    oss << file.rdbuf();
    std::string content = oss.str();

    if (content.empty()) {
        CLFLogger::instance().warn("[Load] empty file: " + filePath);
        return false;
    }

    outMessages = CLFMessageCodec::parseFull(oss.str(), nullptr, nullptr, nullptr,
                                              outSkills, outSummary, outTodos);

    if (outMessages.empty()) {
        // 损坏文件 → 备份为 .bak，不崩溃
        // ⚠️ rename 前必须先关闭文件（sharing violation 隐患，与 loadJsonl 同根因）
        file.close();
        std::error_code ec;
        std::string bakPath = filePath + ".bak";
        fs::rename(fs::u8path(filePath), fs::u8path(bakPath), ec);
        CLFLogger::instance().warn("[Load] corrupted, backed up: " + bakPath);
        return false;
    }

    CLFLogger::instance().info("[Load] success: " + filePath + ", "
                               + std::to_string(outMessages.size()) + " msgs"
                               + (outSkills ? ", " + std::to_string(outSkills->size()) + " skills" : ""));
    return true;
}

// ============================================================================
// list — 最新会话排最前，latest.json 标记 [当前]
// ============================================================================

std::vector<CLFSessionInfo> CLFSessionManager::list(const std::string& dirPath, int limit,
                                                    const std::string* activeFilePath) {
    std::vector<CLFSessionInfo> result;
    std::error_code ec;

    if (!fs::exists(fs::u8path(dirPath), ec) || !fs::is_directory(fs::u8path(dirPath), ec))
        return result;

    const bool hasActive = (activeFilePath != nullptr && !activeFilePath->empty());

    // 旧 latest.json（覆盖式时代遗留，jsonl 方案不再写入）：
    // 仅当无活跃文件时保持现状语义（最前 + [当前]）；有活跃文件时作普通归档参与排序
    std::string latestPath = dirPath + "/latest.json";
    if (fs::exists(fs::u8path(latestPath), ec)
        && fs::is_regular_file(fs::u8path(latestPath), ec)) {
        CLFSessionInfo info;
        info.m_path     = latestPath;
        info.m_isLatest = !hasActive;

        try {
            std::ifstream file(fs::u8path(latestPath));
            std::ostringstream oss;
            oss << file.rdbuf();
            std::string title;
            CLFMessageCodec::parseFull(oss.str(), nullptr, &info.m_savedAt, &title);
            info.m_title = title.empty() ? "(当前会话)" : title;
        } catch (...) {
            info.m_title = "(当前会话)";
        }
        if (info.m_title.empty() || info.m_title == "(untitled)") {
            info.m_title = "(当前会话)";
        }
        result.push_back(std::move(info));
    }

    // 收集归档：.json（排除 latest.json/_incomplete）+ .jsonl（2026-09-02 新格式）
    std::vector<fs::directory_entry> entries;
    for (const auto& entry : fs::directory_iterator(fs::u8path(dirPath), ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().u8string();
        if (name.size() < 5) continue;
        if (!endsWithSuffix(name, ".json") && !endsWithSuffix(name, ".jsonl")) continue;
        if (name.find("_incomplete") != std::string::npos) continue;
        if (name == "latest.json") continue;  // 已处理
        entries.push_back(entry);
    }

    std::sort(entries.begin(), entries.end(),
        [](const fs::directory_entry& a, const fs::directory_entry& b) {
            const auto ta = a.last_write_time();
            const auto tb = b.last_write_time();
            // 时间相等（MinGW libstdc++ 秒级精度下同秒写入）→ 文件名降序兜底：
            // 会话文件名前缀即时间戳，字典序 = 时间序——排序确定性修根
            // （MSVC 100ns 精度下此分支不触发；2026-10-13 GCC 15 实抓）
            if (ta != tb) return ta > tb;
            return a.path().filename().u8string() > b.path().filename().u8string();
        });

    int remaining = limit - static_cast<int>(result.size());
    int count = 0;
    for (const auto& entry : entries) {
        if (count++ >= remaining) break;

        CLFSessionInfo info;
        info.m_path = entry.path().u8string();
        // [当前] 重定义：活跃文件路径匹配（jsonl 时代）；不再依赖 latest.json 存在性
        info.m_isLatest = hasActive && (info.m_path == *activeFilePath);

        try {
            std::string title;
            if (endsWithSuffix(info.m_path, ".jsonl")) {
                // jsonl：title 取首行 header（A3：readHeaderInfo 收敛"读首行+parse"，
                // 与 loadJsonl 共用 parseHeaderLine 单点；解析失败 → false → stem fallback）
                readHeaderInfo(info.m_path, &title, &info.m_savedAt);
            } else {
                std::ifstream file(fs::u8path(info.m_path));
                std::ostringstream oss;
                oss << file.rdbuf();
                CLFMessageCodec::parseFull(oss.str(), nullptr, &info.m_savedAt, &title);
            }
            info.m_title = title.empty() ? "(untitled)" : title;
        } catch (...) {
            // u8string：中文会话标题的 fallback 不再乱码
            info.m_title = entry.path().stem().u8string();
        }
        if (info.m_title.empty() || info.m_title == "(untitled)") {
            if (endsWithSuffix(info.m_path, ".json")) {
                // u8path：窄字符 ifstream 打开按 ANSI 代码页解释路径，中文路径打开失败
                std::ifstream file(fs::u8path(info.m_path));
                std::ostringstream oss2;
                oss2 << file.rdbuf();
                auto msgs = CLFMessageCodec::parse(oss2.str());
                info.m_title = extractTitle(msgs);
            } else {
                info.m_title = entry.path().stem().u8string();
            }
        }
        result.push_back(std::move(info));
    }

    return result;
}

// ============================================================================
// jsonl 追加式保存（设计-会话追加式保存.jsonl.md §3.9，2026-09-02）
// ============================================================================

bool CLFSessionManager::appendHeader(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "header");
}

bool CLFSessionManager::appendTurn(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "turn");
}

bool CLFSessionManager::appendTodoSnapshot(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "todo_snapshot");
}

bool CLFSessionManager::appendComplete(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "complete");
}

bool CLFSessionManager::appendSummary(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "summary");
}

bool CLFSessionManager::appendEventLog(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "event_log");
}

bool CLFSessionManager::appendBackgroundJobLaunch(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "background_job_launch");
}

bool CLFSessionManager::appendBackgroundJobFinish(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "background_job_finish");
}

bool CLFSessionManager::appendSubagentLaunch(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "subagent_launch");
}

bool CLFSessionManager::appendSubagentFinish(const std::string& jsonlPath, const std::string& line) {
    return appendLine(jsonlPath, line, "subagent_finish");
}

bool CLFSessionManager::loadJsonl(const std::string& filePath,
                                  std::vector<CLFMessage>& outMessages,
                                  std::vector<std::string>* outSkills,
                                  CLFSessionSummary* outSummary,
                                  std::vector<CLFTodoItem>* outTodos,
                                  std::vector<CLFTodoItem>* outCompleteTodos,
                                  CLFSessionInfo* outHeaderInfo) {
    CLFLogger::instance().debug("[LoadJsonl] opening: " + filePath);

    std::ifstream file(fs::u8path(filePath));
    if (!file.is_open()) {
        CLFLogger::instance().warn("[LoadJsonl] not found or cannot open: " + filePath);
        return false;
    }

    if (outSkills)         outSkills->clear();
    if (outSummary)        *outSummary = {};
    if (outTodos)          outTodos->clear();
    if (outCompleteTodos)  outCompleteTodos->clear();

    std::vector<CLFMessage>  messages;
    std::vector<CLFTodoItem> latestSnapshot;   // 最后一条可解析 todo_snapshot
    bool                     hasSnapshot = false;
    std::vector<CLFTodoItem> lastTurnTodos;    // 最后带 todos 的 turn 行（旧版/未用快照兼容）
    CLFSessionSummary        latestSummary;
    std::vector<CLFTodoItem> lastComplete;     // 最后一条 complete 行（回显用，J6）
    CLFSessionInfo           headerInfo;
    headerInfo.m_path = filePath;
    // 判损放宽（2026-09-02 实机验收）："无 turn 行但有快照/complete 行"是合法状态
    // （首轮崩溃：turn 未写、snapshot 已 flush）——不得误判损坏备份改名
    bool anyValidLine = false;

    std::string line;
    while (std::getline(file, line)) {
        if (line.empty()) continue;

        nlohmann::json obj;
        try {
            obj = nlohmann::json::parse(line);
        } catch (const nlohmann::json::exception&) {
            // 损坏/撕裂行：跳过，不整体失败（设计 §6 边界表）
            CLFLogger::instance().warn("[LoadJsonl] skip corrupted line: " + filePath);
            continue;
        }

        const std::string type = obj.value("type", "");
        if (type == JsonlType::kHeader) {
            if (outHeaderInfo || outSkills) {
                std::vector<std::string> skills;
                CLFMessageCodec::parseHeaderLine(
                    obj, &headerInfo.m_title, &headerInfo.m_savedAt,
                    nullptr, nullptr, outSkills ? &skills : nullptr);
                if (outSkills) *outSkills = std::move(skills);
            }
            anyValidLine = true;
        } else if (type == JsonlType::kTurn) {
            std::vector<CLFMessage>  turnMsgs;
            std::vector<CLFTodoItem> turnTodos;
            if (CLFMessageCodec::parseTurnLine(obj, turnMsgs, &turnTodos)) {
                for (auto& m : turnMsgs) messages.push_back(std::move(m));
                if (!turnTodos.empty()) lastTurnTodos = std::move(turnTodos);
                anyValidLine = true;
            } else {
                CLFLogger::instance().warn("[LoadJsonl] skip invalid turn line: " + filePath);
            }
        } else if (type == JsonlType::kTodoSnapshot) {
            std::vector<CLFTodoItem> todos;
            if (CLFMessageCodec::parseTodoSnapshotLine(obj, todos)) {
                // 覆盖语义：每读到一条可解析快照就更新（含 clear 产生的空快照——
                // hasSnapshot 置 true 而非看空非空，保证"清单被清空"状态正确恢复）
                latestSnapshot = std::move(todos);
                hasSnapshot    = true;
                anyValidLine   = true;
            } else {
                CLFLogger::instance().warn("[LoadJsonl] skip invalid todo_snapshot line: " + filePath);
            }
        } else if (type == JsonlType::kComplete) {
            std::vector<CLFTodoItem> todos;
            if (CLFMessageCodec::parseCompleteLine(obj, todos)) {
                if (!todos.empty()) lastComplete = std::move(todos);
                anyValidLine = true;
            }
        } else if (type == JsonlType::kSummary) {
            CLFSessionSummary s;
            if (CLFMessageCodec::parseSummaryLine(obj, s)) {
                latestSummary = s;   // 取最后一条可解析摘要
                anyValidLine  = true;
            }
        }
        // 未知 type：静默跳过（向前兼容未来行类型）
    }

    if (!anyValidLine) {
        // 无任何可解析行 → 按损坏文件处理：备份 .bak，不崩溃（照 load 的损坏保护）
        // （2026-09-02 放宽：仅快照/complete 无 turn 行是首轮崩溃的合法残留，
        // 不备份——messages 为空照常返回 true）
        // ⚠️ rename 前必须先关闭文件——MSVC fstream 默认共享模式不含 FILE_SHARE_DELETE，
        // 文件仍打开时 MoveFile 会失败（sharing violation），.bak 备份静默丢失
        file.close();
        std::error_code ec;
        std::string bakPath = filePath + ".bak";
        fs::rename(fs::u8path(filePath), fs::u8path(bakPath), ec);
        CLFLogger::instance().warn("[LoadJsonl] no valid lines, backed up: " + bakPath);
        return false;
    }

    // —— 中断协议闭合 repair-on-load（设计-中断时效性 §11.7，2026-09-23）——
    // 历史会话中的悬空 tool_call（工具批中途中断产生：addAssistantToolCalls
    // 已落库、被跳过的调用永不回填）载入后仍是非法上下文 → 下一次请求可能
    // 被 API 拒绝（"providers reject dangling assistant calls"）。
    // 内存闭合（幂等）：为无结果配对的声明补合成 tool 结果；不写盘——
    // append-only 语义不动，修复仅作用于本次载入。合成结果紧跟其声明
    // （不变量 I3：tool 结果紧随声明之后）
    {
        std::vector<std::string> answeredIds;
        answeredIds.reserve(messages.size());
        for (const auto& m : messages) {
            if (!m.m_toolCallId.empty()) answeredIds.push_back(m.m_toolCallId);
        }
        std::vector<CLFMessage> repaired;
        repaired.reserve(messages.size());
        for (const auto& m : messages) {
            repaired.push_back(m);
            if (m.m_role != "assistant" || m.m_toolCalls.empty()) continue;
            for (const auto& tc : m.m_toolCalls) {
                const bool answered = std::find(answeredIds.begin(), answeredIds.end(),
                                                tc.m_id) != answeredIds.end();
                if (answered) continue;
                CLFMessage toolMsg;
                toolMsg.m_role       = "tool";
                toolMsg.m_toolCallId = tc.m_id;
                toolMsg.m_content =
                    "[interrupted] 该工具调用因用户中断而未执行，未产生任何副作用。"
                    "如仍需要，请重新调用。";
                repaired.push_back(std::move(toolMsg));
                CLFLogger::instance().warn("[LoadJsonl] repaired dangling tool_call: "
                                           + tc.m_id + " in " + filePath);
            }
        }
        messages = std::move(repaired);
    }

    outMessages = std::move(messages);
    if (outSummary)       *outSummary       = latestSummary;
    if (outTodos)         *outTodos         = hasSnapshot ? latestSnapshot : lastTurnTodos;
    if (outCompleteTodos) *outCompleteTodos = lastComplete;
    if (outHeaderInfo)    *outHeaderInfo    = headerInfo;

    CLFLogger::instance().info("[LoadJsonl] success: " + filePath + ", "
                               + std::to_string(outMessages.size()) + " msgs");
    return true;
}

// ============================================================================
// migrateLegacyIncomplete — 启动时迁移旧版 _incomplete.json
// ============================================================================

void CLFSessionManager::migrateLegacyIncomplete(const std::string& dirPath) {
    std::error_code ec;
    if (!fs::exists(dirPath, ec)) return;

    std::string newestPath;
    fs::file_time_type newestTime;
    int count = 0;

    for (const auto& entry : fs::directory_iterator(dirPath, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        if (name.find("_incomplete.json") == std::string::npos) continue;

        ++count;
        auto t = entry.last_write_time(ec);
        if (newestPath.empty() || t > newestTime) {
            // 删除之前找到的"最新"（有更新的了）
            if (!newestPath.empty()) fs::remove(newestPath, ec);
            newestPath = entry.path().string();
            newestTime = t;
        } else {
            // 更旧的直接删除
            fs::remove(entry.path(), ec);
        }
    }

    if (!newestPath.empty()) {
        std::string target = dirPath + "/latest.json";
        // 如果已有 latest.json，保留它，删除旧的 incomplete
        if (fs::exists(target, ec)) {
            fs::remove(newestPath, ec);
            CLFLogger::instance().info("[Migrate] removed legacy incomplete (latest.json already exists)");
        } else {
            fs::rename(newestPath, target, ec);
            CLFLogger::instance().info("[Migrate] legacy _incomplete → latest.json ("
                                       + std::to_string(count) + " files processed)");
        }
    }
}

// ============================================================================
// remove / cleanupOld
// ============================================================================

bool CLFSessionManager::remove(const std::string& filePath) {
    std::error_code ec;
    return fs::remove(filePath, ec);
}

int CLFSessionManager::cleanupOld(const std::string& dirPath, int maxAgeDays,
                                  const std::string* activeFilePath) {
    std::error_code ec;
    if (!fs::exists(dirPath, ec) || !fs::is_directory(dirPath, ec)) return 0;

    auto cutoff = fs::file_time_type::clock::now()
                - std::chrono::hours(24 * maxAgeDays);
    int removed = 0;

    for (const auto& entry : fs::directory_iterator(dirPath, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().u8string();
        if (name.size() < 5) continue;
        // .json 与 .jsonl 一并清理（2026-09-02，设计 §6 边界表）
        if (!endsWithSuffix(name, ".json") && !endsWithSuffix(name, ".jsonl")) continue;
        // 不要清理 latest.json（旧版兼容期的当前会话文件）
        if (name == "latest.json") continue;
        // 活跃会话文件绝不删除（清理是删除动作，与 list 的"不排除仅标记"语义相反）
        if (activeFilePath && !activeFilePath->empty()
            && entry.path().u8string() == *activeFilePath) continue;

        if (entry.last_write_time(ec) < cutoff) {
            if (fs::remove(entry.path(), ec)) ++removed;
        }
    }
    return removed;
}

} // namespace CLF::CLFCore
