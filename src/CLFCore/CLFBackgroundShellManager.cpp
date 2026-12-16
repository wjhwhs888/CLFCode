// CLFBackgroundShellManager.cpp — B2 后台 shell 第一消费者实现

#include "CLFCore/CLFBackgroundShellManager.hpp"

#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFTypes/CLFTextUtil.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <nlohmann/json.hpp>

namespace CLF::CLFCore {

namespace {

CLFBackgroundShellOptions normalizeOptions(CLFBackgroundShellOptions o) {
    if (o.m_maxActive < 1) o.m_maxActive = 1;
    if (o.m_maxActive > 16) o.m_maxActive = 16;
    if (o.m_maxRuntimeSec < 0) o.m_maxRuntimeSec = 0;
    if (o.m_maxRuntimeSec > CLFProcessRunner::kHardTimeoutCapSec) {
        o.m_maxRuntimeSec = CLFProcessRunner::kHardTimeoutCapSec;
    }
    if (o.m_maxOutputBytes < 4096) o.m_maxOutputBytes = 4096;
    if (o.m_maxOutputBytes > 1048576) o.m_maxOutputBytes = 1048576;
    if (o.m_noticeMaxChars < 256) o.m_noticeMaxChars = 256;
    if (o.m_noticeMaxChars > 32768) o.m_noticeMaxChars = 32768;
    return o;
}

CLFExecResult defaultRunner(const CLFExecSpec& spec, const std::function<bool()>& isCancelled) {
    return CLFProcessRunner::run(spec, isCancelled);
}

bool isAllSpace(const std::string& s) {
    for (unsigned char c : s) {
        if (!std::isspace(c)) return false;
    }
    return true;
}

std::string escapeAttr(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '"': out += "&quot;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '\n': case '\r': case '\t': out += ' '; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

std::string formatDurationMs(long long ms) {
    if (ms < 0) ms = 0;
    if (ms < 1000) return std::to_string(ms) + "ms";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1fs", static_cast<double>(ms) / 1000.0);
    return buf;
}

std::string statusForNotice(CLFAsyncTaskStatus status) {
    switch (status) {
    case CLFAsyncTaskStatus::Completed: return "completed";
    case CLFAsyncTaskStatus::Failed:    return "failed";
    case CLFAsyncTaskStatus::Cancelled: return "cancelled";
    case CLFAsyncTaskStatus::Running:   return "running";
    }
    return "unknown";
}

std::string appendLineEnding(std::string s) {
    if (!s.empty() && s.back() != '\n') s.push_back('\n');
    return s;
}

} // namespace

std::string makeBackgroundJobLabel(const std::string& command, std::size_t maxChars) {
    std::string out;
    out.reserve(std::min<std::size_t>(command.size(), 256));
    for (std::size_t i = 0; i < command.size();) {
        const unsigned char c = static_cast<unsigned char>(command[i]);
        if (c < 0x80) {
            if (std::isspace(c) || c < 0x20 || c == 0x7f) {
                if (!out.empty() && out.back() != ' ') out.push_back(' ');
                ++i;
                continue;
            }
            out.push_back(static_cast<char>(c));
            ++i;
        } else {
            std::size_t len = CLFTextUtil::utf8CharLen(command, i);
            if (len == 0 || i + len > command.size()) len = 1;
            out.append(command, i, len);
            i += len;
        }
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.empty()) out = "command";
    if (maxChars == 0) return {};
    // UTF-8 码点截断：不劈多字节字符/代理对
    std::size_t count = 0;
    std::size_t cut = out.size();
    for (std::size_t i = 0; i < out.size();) {
        if (count >= maxChars) { cut = i; break; }
        std::size_t len = CLFTextUtil::utf8CharLen(out, i);
        if (len == 0 || i + len > out.size()) len = 1;
        i += len;
        ++count;
    }
    if (cut < out.size()) out.resize(cut);
    return out;
}

std::string formatBackgroundJobNotice(const CLFBackgroundShellCompletion& completion,
                                      std::size_t maxChars) {
    const CLFAsyncTaskInfo& info = completion.m_info;
    if (info.m_status != CLFAsyncTaskStatus::Completed
        && info.m_status != CLFAsyncTaskStatus::Failed) {
        return {};   // Cancelled/Running 不产生模型通知
    }
    const auto* result = completion.m_result.get();
    const std::string status = statusForNotice(info.m_status);

    std::string body;
    if (info.m_status == CLFAsyncTaskStatus::Failed && !info.m_detail.empty()) {
        body += "detail: " + info.m_detail + "\n";
    }
    if (result) {
        if (!result->m_stdout.empty()) body += "stdout:\n" + appendLineEnding(result->m_stdout);
        if (!result->m_stderr.empty()) body += "stderr:\n" + appendLineEnding(result->m_stderr);
    }
    if (body.empty()) body = "(无输出)\n";

    bool bodyTruncated = false;
    if (maxChars > 0 && body.size() > maxChars) {
        const std::string marker = "\n…（输出已截断）…\n";
        if (maxChars <= marker.size()) {
            body = CLFTextUtil::utf8SafeHead(body, maxChars, "");
        } else {
            const std::size_t budget = maxChars - marker.size();
            const std::size_t headBytes = budget * 3 / 5;
            const std::size_t tailBytes = budget - headBytes;
            body = CLFTextUtil::utf8SafeHead(body, headBytes, "")
                 + marker
                 + CLFTextUtil::utf8SafeTail(body, tailBytes, "");
        }
        bodyTruncated = true;
    }
    if (body.empty() || body.back() != '\n') body += "\n";

    const bool sourceTruncated = result && result->m_truncated;
    const bool truncated = sourceTruncated || bodyTruncated;

    std::string out;
    out += "[系统通知] 后台命令任务结果（不是用户发言）\n";
    out += "<task-notification id=\"" + escapeAttr(info.m_taskId)
         + "\" kind=\"" + escapeAttr(info.m_kind.empty() ? std::string("background_command") : info.m_kind)
         + "\" label=\"" + escapeAttr(info.m_label)
         + "\" status=\"" + status + "\"";
    if (result) out += " exit_code=\"" + std::to_string(result->m_exitCode) + "\"";
    out += " duration=\"" + formatDurationMs(info.m_durationMs) + "\"";
    out += " truncated=\"" + std::string(truncated ? "true" : "false") + "\">\n";
    out += body;
    out += "</task-notification>";
    return out;
}

CLFBackgroundShellOptions backgroundShellOptionsFromConfig(const CLFAgentConfig& config) {
    CLFBackgroundShellOptions o;
    o.m_maxActive = static_cast<std::size_t>(config.m_backgroundCommandMaxActive > 0
                                                ? config.m_backgroundCommandMaxActive : 1);
    o.m_autoWake = config.m_backgroundCommandAutoWake;
    o.m_maxRuntimeSec = config.m_backgroundCommandMaxRuntimeSec;
    o.m_maxOutputBytes = static_cast<std::size_t>(config.m_backgroundCommandMaxOutputBytes > 0
                                                     ? config.m_backgroundCommandMaxOutputBytes : 1);
    o.m_noticeMaxChars = static_cast<std::size_t>(config.m_backgroundCommandResultMaxChars > 0
                                                     ? config.m_backgroundCommandResultMaxChars : 1);
    return normalizeOptions(o);
}

CLFBackgroundShellManager::CLFBackgroundShellManager(const CLFBackgroundShellOptions& options)
    : CLFBackgroundShellManager(options, CLFBackgroundRunner{}) {}

CLFBackgroundShellManager::CLFBackgroundShellManager(const CLFBackgroundShellOptions& options,
                                                     CLFBackgroundRunner runner)
    : m_options(normalizeOptions(options))
    , m_runner(runner ? std::move(runner) : CLFBackgroundRunner(defaultRunner))
    , m_tasks(m_options.m_maxActive)
    , m_autoWake(m_options.m_autoWake) {
    static std::atomic<std::uint64_t> nextEpoch{1};
    m_activityEpoch = nextEpoch.fetch_add(1, std::memory_order_relaxed);
    m_tasks.setActivityChangedCallback([this] { publishActivitySnapshot(); });
    publishActivitySnapshot();
}

CLFBackgroundShellManager::~CLFBackgroundShellManager() {
    setActivityChangedNotifier(nullptr);
    m_tasks.setActivityChangedCallback(nullptr);
    m_tasks.cancelAllAndJoin("exit");
}

std::shared_ptr<const CLF::CLFTypes::CLFActivitySnapshot>
CLFBackgroundShellManager::current() const {
    return std::atomic_load(&m_activityPublished);
}

void CLFBackgroundShellManager::setActivityChangedNotifier(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(m_activityNotifierMutex);
    m_activityChangedNotifier = std::move(cb);
}

void CLFBackgroundShellManager::publishActivitySnapshot() {
    using namespace CLF::CLFTypes;
    std::shared_ptr<const CLFActivitySnapshot> published;
    {
        std::lock_guard<std::mutex> publishLock(m_activityPublishMutex);
        auto snap = std::make_shared<CLFActivitySnapshot>();
        snap->m_epoch = m_activityEpoch;
        snap->m_revision = ++m_activityRevision;
        const auto active = m_tasks.listTasks();
        snap->m_items.reserve(active.size());
        for (const auto& info : active) {
            CLFActivityItem item;
            item.m_id = info.m_taskId;
            item.m_kind = CLFActivityKind::BackgroundJob;
            item.m_name = info.m_label;
            item.m_status = CLFActivityStatus::Running;
            item.m_startedAtMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                info.m_startedAt.time_since_epoch()).count();
            item.m_progress = std::nullopt;
            snap->m_items.push_back(std::move(item));
        }
        published = std::shared_ptr<const CLFActivitySnapshot>(std::move(snap));
        std::atomic_store(&m_activityPublished, published);
    }
    std::function<void()> notifier;
    {
        std::lock_guard<std::mutex> lk(m_activityNotifierMutex);
        notifier = m_activityChangedNotifier;
    }
    if (notifier) {
        try { notifier(); } catch (...) {}
    }
}

bool CLFBackgroundShellManager::launch(const std::string& command, const std::string& cwdUtf8,
                                       std::string& outTaskId, std::string& outError) {
    outTaskId.clear();
    outError.clear();
    if (command.empty() || isAllSpace(command)) {
        outError = "command is empty";
        return false;
    }
    const std::string label = makeBackgroundJobLabel(command);
    const std::string parentFile = m_sessionFileGetter ? m_sessionFileGetter() : std::string();

    CLFExecSpec execSpec;
    execSpec.m_command = command;
    execSpec.m_cwdUtf8 = cwdUtf8;
    execSpec.m_maxOutputBytes = m_options.m_maxOutputBytes;
    const int runtimeSec = m_options.m_maxRuntimeSec;
    if (runtimeSec <= 0) {
        execSpec.m_noTimeout = true;
        execSpec.m_timeoutSec = 1;   // 占位；m_noTimeout=true 时 ProcessRunner 不用 deadline
    } else {
        execSpec.m_noTimeout = false;
        execSpec.m_timeoutSec = runtimeSec;
    }

    CLFBackgroundRunner runner = m_runner;
    CLFAsyncTaskSpec spec;
    spec.m_kind = "background_command";
    spec.m_label = label;
    spec.m_idPrefix = "job";
    spec.m_work = [runner, execSpec, runtimeSec](CLFAsyncTaskContext& ctx) {
        const CLFExecResult r = runner(execSpec, [&ctx]() { return ctx.cancelRequested(); });
        auto result = std::make_shared<CLFBackgroundShellResult>();
        result->m_command = execSpec.m_command;
        result->m_cwd = execSpec.m_cwdUtf8;
        result->m_exitCode = r.m_exitCode;
        result->m_timedOut = r.m_timedOut;
        result->m_interrupted = r.m_interrupted;
        result->m_launchFailed = r.m_launchFailed;
        result->m_truncated = r.m_truncated;
        result->m_errorKind = r.m_errorKind;
        result->m_stdout = r.m_stdout;
        result->m_stderr = r.m_stderr;

        CLFAsyncTaskStatus status = CLFAsyncTaskStatus::Completed;
        if (r.m_interrupted || ctx.cancelRequested()) {
            status = CLFAsyncTaskStatus::Cancelled;
        } else if (r.m_launchFailed || r.m_timedOut) {
            status = CLFAsyncTaskStatus::Failed;
        }
        std::string detail;
        if (status == CLFAsyncTaskStatus::Cancelled) {
            detail = "cancelled";
        } else if (status == CLFAsyncTaskStatus::Failed) {
            if (r.m_timedOut) {
                detail = "timeout after " + std::to_string(runtimeSec) + "s";
            } else if (!r.m_errorKind.empty()) {
                detail = r.m_errorKind;
            } else if (!r.m_stderr.empty()) {
                detail = "launch failed";
            } else {
                detail = "failed";
            }
        } else {
            detail = "exit " + std::to_string(r.m_exitCode);
        }
        ctx.finish(status, detail, result);
    };
    spec.m_onLaunched = [parentFile, label, command, cwdUtf8](const CLFAsyncTaskInfo& info) {
        if (parentFile.empty()) return;
        try {
            const std::string ts = CLFSessionManager::timestampNow();
            const std::string line = CLFMessageCodec::serializeBackgroundJobLaunchLine(
                info.m_taskId, label, command, cwdUtf8, ts);
            if (!CLFSessionManager::appendBackgroundJobLaunch(parentFile, line)) {
                CLFLogger::instance().warn("[BackgroundShell] launch record append failed: " + parentFile);
            }
        } catch (const std::exception& e) {
            CLFLogger::instance().warn(std::string("[BackgroundShell] launch record error: ") + e.what());
        } catch (...) {}
    };
    spec.m_onTerminal = [parentFile](const CLFAsyncTaskInfo& info, const CLFAsyncTaskResult* rawResult) {
        if (parentFile.empty()) return;
        int exitCode = -1;
        if (const auto* sr = dynamic_cast<const CLFBackgroundShellResult*>(rawResult)) {
            exitCode = sr->m_exitCode;
        }
        try {
            const std::string ts = CLFSessionManager::timestampNow();
            const std::string line = CLFMessageCodec::serializeBackgroundJobFinishLine(
                info.m_taskId, clfAsyncTaskStatusToString(info.m_status), exitCode,
                info.m_durationMs, info.m_detail, ts);
            if (!CLFSessionManager::appendBackgroundJobFinish(parentFile, line)) {
                CLFLogger::instance().warn("[BackgroundShell] finish record append failed: " + parentFile);
            }
        } catch (const std::exception& e) {
            CLFLogger::instance().warn(std::string("[BackgroundShell] finish record error: ") + e.what());
        } catch (...) {}
    };

    const bool ok = m_tasks.launch(spec, outTaskId, outError);
    if (!ok) {
        static const std::string kBaseLimit = "max active tasks reached";
        if (outError.find(kBaseLimit) != std::string::npos) {
            outError = "后台任务已达并发上限（" + std::to_string(m_options.m_maxActive) + "）";
        }
        return false;
    }
    return true;
}

std::vector<CLFBackgroundShellCompletion> CLFBackgroundShellManager::takeCompletions() {
    std::vector<CLFBackgroundShellCompletion> out;
    auto base = m_tasks.takeCompletions();
    out.reserve(base.size());
    for (auto& c : base) {
        CLFBackgroundShellCompletion item;
        item.m_info = std::move(c.m_info);
        if (c.m_result) {
            item.m_result = std::dynamic_pointer_cast<const CLFBackgroundShellResult>(c.m_result);
        }
        out.push_back(std::move(item));
    }
    return out;
}

std::vector<CLFAsyncTaskInfo> CLFBackgroundShellManager::listTasks() const {
    return m_tasks.listTasks();
}

int CLFBackgroundShellManager::activeCount() const { return m_tasks.activeCount(); }
bool CLFBackgroundShellManager::hasPendingWork() const { return m_tasks.hasPendingWork(); }
bool CLFBackgroundShellManager::hasCompletions() const { return m_tasks.hasCompletions(); }
void CLFBackgroundShellManager::waitForIdle() { m_tasks.waitForIdle(); }
bool CLFBackgroundShellManager::cancel(const std::string& taskId, const char* source) {
    return m_tasks.cancel(taskId, source);
}
int CLFBackgroundShellManager::cancelAll(const char* source) { return m_tasks.cancelAll(source); }

void CLFBackgroundShellManager::cancelAllAndJoin(const char* source) {
    m_tasks.cancelAllAndJoin(source);
    std::lock_guard<std::mutex> lk(m_recoveredMutex);
    m_recovered.clear();
}

void CLFBackgroundShellManager::discardCompletions() {
    m_tasks.discardCompletions();
    std::lock_guard<std::mutex> lk(m_recoveredMutex);
    m_recovered.clear();
}

void CLFBackgroundShellManager::setWakeCallback(std::function<void()> cb) {
    m_tasks.setWakeCallback(std::move(cb));
}
void CLFBackgroundShellManager::setAutoWake(bool on) { m_autoWake.store(on); }
bool CLFBackgroundShellManager::autoWake() const { return m_autoWake.load(); }
void CLFBackgroundShellManager::setSessionFileGetter(std::function<std::string()> getter) {
    m_sessionFileGetter = std::move(getter);
}

std::vector<CLFBackgroundJobNotice> CLFBackgroundShellManager::takeRecoveredNotices() {
    std::vector<CLFBackgroundJobNotice> out;
    std::lock_guard<std::mutex> lk(m_recoveredMutex);
    out.swap(m_recovered);
    return out;
}

std::vector<CLFBackgroundJobNotice> CLFBackgroundShellManager::reconcileSession(
    const std::string& sessionFile) {
    struct LaunchRec { std::string m_label; };
    struct FinishRec { std::string m_status; std::string m_detail; int m_exitCode = -1; };
    std::map<std::string, LaunchRec> launches;
    std::vector<std::string> launchOrder;
    std::map<std::string, FinishRec> finishes;
    std::set<std::string> delivered;

    try {
        std::ifstream in(std::filesystem::u8path(sessionFile));
        if (!in.is_open()) return {};
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            nlohmann::json obj;
            try { obj = nlohmann::json::parse(line); } catch (...) { continue; }
            if (!obj.is_object()) continue;
            const std::string type = obj.value("type", "");
            if (type == "background_job_launch") {
                const std::string id = obj.value("taskId", "");
                if (id.empty()) continue;
                if (launches.find(id) == launches.end()) {
                    LaunchRec rec;
                    rec.m_label = obj.value("label", "");
                    launches.emplace(id, std::move(rec));
                    launchOrder.push_back(id);
                }
            } else if (type == "background_job_finish") {
                const std::string id = obj.value("taskId", "");
                if (id.empty()) continue;
                FinishRec rec;
                rec.m_status = obj.value("status", "");
                rec.m_detail = obj.value("detail", "");
                if (obj.contains("exitCode") && obj["exitCode"].is_number_integer()) {
                    rec.m_exitCode = obj["exitCode"].get<int>();
                }
                finishes[id] = std::move(rec);   // 同 id 多条 finish：最后一条
            } else if (type == "turn") {
                if (!obj.contains("messages") || !obj["messages"].is_array()) continue;
                for (const auto& m : obj["messages"]) {
                    if (!m.is_object()) continue;
                    if (m.value("subtype", "") != "background-job-notice") continue;
                    const std::string id = m.value("taskId", "");
                    if (!id.empty()) delivered.insert(id);
                }
            }
        }
    } catch (...) {
        return {};
    }

    std::vector<CLFBackgroundJobNotice> notices;
    for (const auto& id : launchOrder) {
        if (delivered.count(id)) continue;   // 已交付：静默
        const auto& rec = launches[id];
        const std::string label = rec.m_label.empty() ? std::string("command") : rec.m_label;
        const auto fit = finishes.find(id);
        if (fit == finishes.end()) {
            CLFBackgroundJobNotice n;
            n.m_taskId = id;
            n.m_text = "后台任务 " + label + "（" + id + "）运行期中断，结果不可信。";
            notices.push_back(std::move(n));
            continue;
        }
        const FinishRec& f = fit->second;
        if (f.m_status == "cancelled") continue;   // 用户主动取消：静默
        if (f.m_status != "completed" && f.m_status != "failed") {
            try {
                CLFLogger::instance().warn("[BackgroundShell] reconcile unknown status for " + id + ": " + f.m_status);
            } catch (...) {}
            continue;
        }
        CLFBackgroundJobNotice n;
        n.m_taskId = id;
        std::string text = "后台任务 " + label + "（" + id + "）已结束但结果未送达";
        if (f.m_exitCode >= 0) text += "（exit " + std::to_string(f.m_exitCode) + "）";
        if (f.m_status == "failed" && !f.m_detail.empty()
            && f.m_detail.rfind("exit ", 0) != 0) {
            text += "：" + f.m_detail;
        }
        text += "；输出不可恢复。";
        n.m_text = std::move(text);
        notices.push_back(std::move(n));
    }
    {
        std::lock_guard<std::mutex> lk(m_recoveredMutex);
        m_recovered.insert(m_recovered.end(), notices.begin(), notices.end());
    }
    return notices;
}

} // namespace CLF::CLFCore
