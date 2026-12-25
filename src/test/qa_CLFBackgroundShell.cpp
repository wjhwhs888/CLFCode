// qa_CLFBackgroundShell.cpp — B2 后台 shell 管理器/格式化/落盘对账/真实进程测试
// 设计：.dsh/plans/design/设计-共享异步任务底座与后台shell.md；用例 BS-01～19、BP-01～10。

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFCore/CLFBackgroundNoticeQueue.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFLogger.hpp"
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFNetwork/ICLFHttpClient.hpp"
#include "CLFTools/CLFBackgroundShellTool.hpp"
#include "CLFTypes/CLFTextUtil.hpp"

using namespace boost::ut;
using namespace std::chrono_literals;
using CLF::CLFCore::CLFAsyncTaskInfo;
using CLF::CLFCore::CLFAsyncTaskStatus;
using CLF::CLFCore::CLFBackgroundShellCompletion;
using CLF::CLFCore::CLFBackgroundShellManager;
using CLF::CLFCore::CLFBackgroundShellOptions;
using CLF::CLFCore::CLFBackgroundShellResult;
using CLF::CLFCore::CLFExecResult;
using CLF::CLFCore::CLFExecSpec;
using CLF::CLFCore::CLFMessageCodec;
using CLF::CLFCore::CLFMessage;
using CLF::CLFCore::CLFTextUtil;
using CLF::CLFCore::formatBackgroundJobNotice;
using CLF::CLFCore::makeBackgroundJobLabel;

namespace {

bool waitUntil(const std::function<bool()>& pred, int timeoutMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(2ms);
    }
    return pred();
}

bool waitIdleBounded(CLFBackgroundShellManager& mgr, int timeoutMs = 5000) {
    return waitUntil([&] { return mgr.activeCount() == 0; }, timeoutMs);
}

int utf8CodePoints(const std::string& s) {
    int n = 0;
    for (size_t i = 0; i < s.size();) {
        const size_t len = CLFTextUtil::utf8CharLen(s, i);
        i += (len == 0 ? 1 : len);
        ++n;
    }
    return n;
}

bool validUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if (c < 0x80) len = 1;
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        else return false;
        if (i + len > s.size()) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += len;
    }
    return true;
}

CLFExecResult makeResult(int exitCode, const std::string& out = "", const std::string& err = "") {
    CLFExecResult r;
    r.m_exitCode = exitCode;
    r.m_stdout = out;
    r.m_stderr = err;
    return r;
}

CLFBackgroundShellOptions baseOpts() {
    CLFBackgroundShellOptions o;
    o.m_maxActive = 4;
    o.m_autoWake = true;
    o.m_maxRuntimeSec = 0;
    o.m_maxOutputBytes = 262144;
    o.m_noticeMaxChars = 4000;
    return o;
}

std::optional<CLFBackgroundShellCompletion> runFakeOnce(const CLFBackgroundShellOptions& opts,
                                                        const CLFExecResult& reply) {
    CLFBackgroundShellManager mgr(opts, [reply](const CLFExecSpec&, const std::function<bool()>&) {
        return reply;
    });
    std::string id, err;
    if (!mgr.launch("echo fake", "", id, err)) return std::nullopt;
    if (!waitIdleBounded(mgr)) return std::nullopt;
    auto batch = mgr.takeCompletions();
    if (batch.size() != 1_ul) return std::nullopt;
    return batch[0];
}

std::vector<nlohmann::json> readLines(const std::string& path) {
    std::vector<nlohmann::json> out;
    std::ifstream f(std::filesystem::u8path(path));
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        try { out.push_back(nlohmann::json::parse(line)); } catch (...) {}
    }
    return out;
}

void writeLine(const std::string& path, const std::string& line) {
    std::ofstream f(std::filesystem::u8path(path), std::ios::app | std::ios::binary);
    f << line << "\n";
}

class QueueHttp final : public CLF::CLFNetwork::ICLFHttpClient {
public:
    std::deque<CLF::CLFNetwork::CLFHttpResponse> m_sync;
    void setTimeout(int) override {}
    void abort() override {}
    CLF::CLFNetwork::CLFHttpResponse postJson(const std::string&, const std::string&) override {
        if (m_sync.empty()) throw std::runtime_error("QueueHttp exhausted");
        auto r = m_sync.front();
        m_sync.pop_front();
        return r;
    }
    CLF::CLFNetwork::CLFHttpResponse postJsonStream(
        const std::string&, const std::string&, std::function<void(const std::string&)>) override {
        throw std::runtime_error("QueueHttp: stream not expected");
    }
};

std::string stopBody(const std::string& content) {
    nlohmann::json msg{{"role", "assistant"}, {"content", content}};
    nlohmann::json choice{{"message", msg}, {"finish_reason", "stop"}};
    nlohmann::json body{{"choices", nlohmann::json::array({choice})}};
    return body.dump();
}

std::string bgToolCallBody(const std::string& id, const std::string& argsJson) {
    nlohmann::json fn{{"name", "run_command_background"}, {"arguments", argsJson}};
    nlohmann::json tc{{"id", id}, {"type", "function"}, {"function", fn}};
    nlohmann::json msg{{"role", "assistant"}, {"content", nullptr},
                       {"tool_calls", nlohmann::json::array({tc})}};
    nlohmann::json choice{{"message", msg}, {"finish_reason", "tool_calls"}};
    nlohmann::json body{{"choices", nlohmann::json::array({choice})}};
    return body.dump();
}

const CLF::CLFCore::CLFTool* findTool(const CLF::CLFCore::CLFAgentLoop& agent,
                                      const std::string& name) {
    for (const auto& t : agent.getTools()) if (t.m_name == name) return &t;
    return nullptr;
}

} // anonymous namespace

const boost::ut::suite<"CLFBackgroundShell"> tests = [] {
    // ======================= 纯函数 / fake runner =======================

    "BS-01 makeBackgroundJobLabel：控制符/空白/码点截断/空命令"_test = [] {
        expect(makeBackgroundJobLabel("  echo\n\thello\t world  ") == std::string("echo hello world"));
        expect(makeBackgroundJobLabel(" \n\t\r ") == std::string("command"));
        expect(makeBackgroundJobLabel("") == std::string("command"));
        std::string longZh;
        for (int i = 0; i < 60; ++i) longZh += "中";
        const std::string cutZh = makeBackgroundJobLabel(longZh, 40);
        expect(utf8CodePoints(cutZh) == 40);
        expect(validUtf8(cutZh));
        std::string longEmoji;
        for (int i = 0; i < 50; ++i) longEmoji += "😀";
        const std::string cutEmoji = makeBackgroundJobLabel(longEmoji, 40);
        expect(utf8CodePoints(cutEmoji) == 40);
        expect(validUtf8(cutEmoji));
        // 控制字符替换为空格而不是消失
        expect(makeBackgroundJobLabel("a\x01\x02" "b") == std::string("a b"));
    };

    "BS-02/03 formatBackgroundJobNotice：Completed/Failed/空输出/属性转义/取消无通知"_test = [] {
        CLFBackgroundShellCompletion c;
        c.m_info.m_taskId = "job-1234abcd";
        c.m_info.m_kind = "background_command";
        c.m_info.m_label = "build & test";
        c.m_info.m_status = CLFAsyncTaskStatus::Completed;
        c.m_info.m_durationMs = 1200;
        c.m_info.m_detail = "exit 0";
        auto r = std::make_shared<CLFBackgroundShellResult>();
        r->m_exitCode = 0;
        r->m_stdout = "hello\nworld\n";
        r->m_stderr = "warn-line\n";
        c.m_result = r;
        const std::string notice = formatBackgroundJobNotice(c);
        expect(notice.find("[系统通知] 后台命令任务结果") != std::string::npos);
        expect(notice.find("<task-notification id=\"job-1234abcd\"") != std::string::npos);
        expect(notice.find("kind=\"background_command\"") != std::string::npos);
        expect(notice.find("label=\"build &amp; test\"") != std::string::npos);
        expect(notice.find("status=\"completed\"") != std::string::npos);
        expect(notice.find("exit_code=\"0\"") != std::string::npos);
        expect(notice.find("duration=\"1.2s\"") != std::string::npos);
        expect(notice.find("truncated=\"false\"") != std::string::npos);
        expect(notice.find("stdout:\nhello\nworld\n") != std::string::npos);
        expect(notice.find("stderr:\nwarn-line\n") != std::string::npos);
        expect(notice.find("</task-notification>") != std::string::npos);

        // 空输出仍至少有状态/退出码/duration
        r->m_stdout.clear();
        r->m_stderr.clear();
        const std::string emptyNotice = formatBackgroundJobNotice(c);
        expect(emptyNotice.find("(无输出)") != std::string::npos);
        expect(emptyNotice.find("exit_code=\"0\"") != std::string::npos);

        // Failed（无 result，异常兜底）：detail 正文；无 exit_code
        c.m_info.m_status = CLFAsyncTaskStatus::Failed;
        c.m_info.m_detail = "exception: boom";
        c.m_result.reset();
        const std::string failNotice = formatBackgroundJobNotice(c);
        expect(failNotice.find("status=\"failed\"") != std::string::npos);
        expect(failNotice.find("detail: exception: boom") != std::string::npos);
        expect(failNotice.find("exit_code=") == std::string::npos);

        // result.m_truncated 透传属性
        c.m_info.m_status = CLFAsyncTaskStatus::Completed;
        c.m_info.m_detail = "exit 0";
        auto rt = std::make_shared<CLFBackgroundShellResult>();
        rt->m_exitCode = 0;
        rt->m_truncated = true;
        rt->m_stdout = "ok\n";
        c.m_result = rt;
        expect(formatBackgroundJobNotice(c).find("truncated=\"true\"") != std::string::npos);

        // 非 Completed/Failed 不生成通知
        c.m_info.m_status = CLFAsyncTaskStatus::Cancelled;
        expect(formatBackgroundJobNotice(c).empty());
        c.m_info.m_status = CLFAsyncTaskStatus::Running;
        expect(formatBackgroundJobNotice(c).empty());
    };

    "BS-04 通知正文按 maxChars 头60%/尾40%截断：UTF-8 安全、标记、边界"_test = [] {
        CLFBackgroundShellCompletion c;
        c.m_info.m_taskId = "job-abcdef12";
        c.m_info.m_kind = "background_command";
        c.m_info.m_label = "long-output";
        c.m_info.m_status = CLFAsyncTaskStatus::Completed;
        c.m_info.m_detail = "exit 0";
        c.m_info.m_durationMs = 250;
        auto r = std::make_shared<CLFBackgroundShellResult>();
        r->m_exitCode = 0;
        r->m_stdout = "HEAD_MARK_" + std::string(20000, 'a') + "_TAIL_MARK";
        c.m_result = r;
        const std::size_t maxChars = 500;
        const std::string notice = formatBackgroundJobNotice(c, maxChars);
        expect(notice.find("…（输出已截断）…") != std::string::npos);
        expect(notice.find("truncated=\"true\"") != std::string::npos);
        expect(notice.size() < 5000_ul);   // 原始 2 万字节不在了；总长仅包装+限额
        expect(notice.find("HEAD_MARK") != std::string::npos);
        expect(notice.find("_TAIL_MARK") != std::string::npos);
        expect(notice.find(std::string(5000, 'a')) == std::string::npos);
        expect(validUtf8(notice));
        // 仅大于上限才截；未超时无标记、truncated=false
        r->m_stdout = "short output";
        const std::string small = formatBackgroundJobNotice(c, maxChars);
        expect(small.find("…（输出已截断）…") == std::string::npos);
        expect(small.find("truncated=\"false\"") != std::string::npos);
        // 中文长输出 UTF-8 安全，不劈半
        r->m_stdout = std::string(2000, 'x');
        for (int i = 0; i < 800; ++i) r->m_stdout += "中文";
        const std::string zh = formatBackgroundJobNotice(c, 600);
        expect(validUtf8(zh));
        expect(zh.find("…（输出已截断）…") != std::string::npos);
    };

    "BS-05 options clamp 与 CLFExecSpec 透传（m_noTimeout/超时/输出限额）"_test = [] {
        {
            CLFBackgroundShellManager mgr(baseOpts(), [](const CLFExecSpec&, const std::function<bool()>&) {
                return makeResult(0);
            });
            expect(mgr.options().m_maxActive == 4_ul);
            expect(mgr.options().m_maxRuntimeSec == 0);
            expect(mgr.autoWake());
        }
        {
            CLFBackgroundShellOptions o;
            o.m_maxActive = 0;          // →1
            o.m_maxRuntimeSec = -5;     // →0
            o.m_maxOutputBytes = 1;     // →4096
            o.m_noticeMaxChars = 1;     // →256
            o.m_autoWake = false;
            CLFBackgroundShellManager mgr(o);
            expect(mgr.options().m_maxActive == 1_ul);
            expect(mgr.options().m_maxRuntimeSec == 0);
            expect(mgr.options().m_maxOutputBytes == 4096_ul);
            expect(mgr.options().m_noticeMaxChars == 256_ul);
            expect(!mgr.autoWake());
        }
        {
            CLFBackgroundShellOptions o = baseOpts();
            o.m_maxActive = 99; o.m_maxRuntimeSec = 99999; o.m_maxOutputBytes = 999999999; o.m_noticeMaxChars = 999999;
            CLFBackgroundShellManager mgr(o);
            expect(mgr.options().m_maxActive == 16_ul);
            expect(mgr.options().m_maxRuntimeSec == 3600);
            expect(mgr.options().m_maxOutputBytes == 1048576_ul);
            expect(mgr.options().m_noticeMaxChars == 32768_ul);
        }
        {
            CLFExecSpec seen;
            bool called = false;
            CLFBackgroundShellOptions o = baseOpts();
            o.m_maxOutputBytes = 5000;
            CLFBackgroundShellManager mgr(o, [&](const CLFExecSpec& s, const std::function<bool()>&) {
                seen = s; called = true; return makeResult(0, "ok");
            });
            std::string id, err;
            expect(mgr.launch("echo pass", "sub", id, err));
            expect(waitIdleBounded(mgr));
            mgr.takeCompletions();
            expect(called);
            expect(seen.m_command == std::string("echo pass"));
            expect(seen.m_cwdUtf8 == std::string("sub"));
            expect(seen.m_noTimeout);
            expect(seen.m_maxOutputBytes == 5000_ul);
        }
        {
            CLFExecSpec seen; seen.m_timeoutSec = 0;
            CLFBackgroundShellOptions o = baseOpts(); o.m_maxRuntimeSec = 17;
            CLFBackgroundShellManager mgr(o, [&](const CLFExecSpec& s, const std::function<bool()>&) {
                seen = s; return makeResult(0);
            });
            std::string id, err;
            expect(mgr.launch("echo timed", "", id, err));
            expect(waitIdleBounded(mgr));
            mgr.takeCompletions();
            expect(!seen.m_noTimeout);
            expect(seen.m_timeoutSec == 17);
        }
    };

    "BS-06 maxActive：第 2 个被拒含中文并发上限；终态后放行"_test = [] {
        CLFBackgroundShellOptions o = baseOpts(); o.m_maxActive = 1;
        std::atomic<bool> release{false};
        std::atomic<bool> started{false};
        CLFBackgroundShellManager mgr(o, [&](const CLFExecSpec&, const std::function<bool()>&) {
            started = true;
            while (!release.load()) std::this_thread::sleep_for(1ms);
            return makeResult(0, "first-ok");
        });
        std::string id, err;
        expect(mgr.launch("echo first", "", id, err));
        expect(waitUntil([&] { return started.load(); }));
        std::string id2, err2;
        expect(!mgr.launch("echo second", "", id2, err2));
        expect(err2.find("并发上限") != std::string::npos);
        expect(err2.find("1") != std::string::npos);
        expect(mgr.activeCount() == 1);
        release = true;
        expect(waitIdleBounded(mgr));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        std::string id3, err3;
        expect(mgr.launch("echo third", "", id3, err3));
        expect(waitIdleBounded(mgr));
        auto batch2 = mgr.takeCompletions();
        expect(batch2.size() == 1_ul);
        if (batch2.size() == 1_ul) expect(batch2[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
        // 非法 command 不创建任务
        std::string id4, err4;
        expect(!mgr.launch("   \t", "", id4, err4));
        expect(!err4.empty());
        expect(mgr.activeCount() == 0);
    };

    "BS-07 fake cancel：Cancelled 不入队不唤醒；忽略取消而自然完成也强制 Cancelled"_test = [] {
        {
            CLFBackgroundShellOptions o = baseOpts();
            std::atomic<bool> started{false};
            std::atomic<bool> sawCancel{false};
            std::atomic<int> wakeCount{0};
            CLFBackgroundShellManager mgr(o, [&](const CLFExecSpec&, const std::function<bool()>& cancel) {
                started = true;
                while (!cancel()) std::this_thread::sleep_for(1ms);
                sawCancel = cancel();
                CLFExecResult r = makeResult(-1);
                r.m_interrupted = true;
                r.m_errorKind = "interrupted";
                return r;
            });
            mgr.setWakeCallback([&] { ++wakeCount; });
            std::string id, err;
            expect(mgr.launch("echo cancel", "", id, err));
            expect(waitUntil([&] { return started.load(); }));
            expect(mgr.cancel(id, "kill"));
            expect(waitIdleBounded(mgr));
            expect(sawCancel.load());
            expect(mgr.takeCompletions().empty());
            expect(wakeCount == 0);
            expect(mgr.activeCount() == 0);
        }
        {
            // fake runner 忽略取消旗标并返回成功：已 cancel → base 强制 Cancelled
            std::atomic<bool> release{false};
            std::atomic<bool> started{false};
            CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
                started = true;
                while (!release.load()) std::this_thread::sleep_for(1ms);
                return makeResult(0, "looks-success");
            });
            std::atomic<int> wakeCount{0};
            mgr.setWakeCallback([&] { ++wakeCount; });
            std::string id, err;
            expect(mgr.launch("echo ignore-cancel", "", id, err));
            expect(waitUntil([&] { return started.load(); }));
            expect(mgr.cancel(id, "kill"));
            release = true;
            expect(waitIdleBounded(mgr));
            expect(mgr.takeCompletions().empty());
            expect(wakeCount == 0);
        }
    };

    "BS-02b 结果映射：exit0/非0→Completed；launchFailed/timedOut→Failed；errorKind 透传"_test = [] {
        {
            auto c = runFakeOnce(baseOpts(), makeResult(0, "stdout-ok", "stderr-ok"));
            expect(c.has_value());
            if (c) {
                expect(c->m_info.m_status == CLFAsyncTaskStatus::Completed);
                expect(c->m_info.m_detail == std::string("exit 0"));
                expect(c->m_result != nullptr);
                if (c->m_result) {
                    expect(c->m_result->m_exitCode == 0);
                    expect(c->m_result->m_stdout == std::string("stdout-ok"));
                    expect(c->m_result->m_stderr == std::string("stderr-ok"));
                }
            }
        }
        {
            auto c = runFakeOnce(baseOpts(), makeResult(1, "", "no match"));
            expect(c.has_value());
            if (c) {
                expect(c->m_info.m_status == CLFAsyncTaskStatus::Completed);
                expect(c->m_info.m_detail == std::string("exit 1"));
                if (c->m_result) expect(c->m_result->m_exitCode == 1);
            }
        }
        {
            CLFExecResult r = makeResult(-1);
            r.m_launchFailed = true;
            r.m_errorKind = "not_found";
            auto c = runFakeOnce(baseOpts(), r);
            expect(c.has_value());
            if (c) {
                expect(c->m_info.m_status == CLFAsyncTaskStatus::Failed);
                expect(c->m_info.m_detail == std::string("not_found"));
            }
        }
        {
            CLFBackgroundShellOptions o = baseOpts(); o.m_maxRuntimeSec = 30;
            CLFExecResult r = makeResult(-1);
            r.m_timedOut = true; r.m_errorKind = "timeout";
            auto c = runFakeOnce(o, r);
            expect(c.has_value());
            if (c) {
                expect(c->m_info.m_status == CLFAsyncTaskStatus::Failed);
                expect(c->m_info.m_detail.find("timeout after 30s") != std::string::npos);
                expect(c->m_result);
                if (c->m_result) expect(c->m_result->m_timedOut);
            }
        }
        {
            CLFExecResult r = makeResult(1, "output", "err");
            r.m_errorKind = "not_found";
            r.m_truncated = true;
            auto c = runFakeOnce(baseOpts(), r);
            expect(c.has_value());
            if (c) {
                expect(c->m_info.m_status == CLFAsyncTaskStatus::Completed);
                expect(c->m_result);
                if (c->m_result) {
                    expect(c->m_result->m_errorKind == std::string("not_found"));
                    expect(c->m_result->m_truncated);
                }
                expect(formatBackgroundJobNotice(*c).find("truncated=\"true\"") != std::string::npos);
            }
        }
    };

    "BS-09 fake runner 抛异常→Failed detail exception，无 result，入队/wake 仍工作"_test = [] {
        std::atomic<int> wakeCount{0};
        CLFBackgroundShellManager mgr(baseOpts(), [](const CLFExecSpec&, const std::function<bool()>&)
                                           -> CLFExecResult {
            throw std::runtime_error("runner-boom");
        });
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::string id, err;
        expect(mgr.launch("echo boom", "", id, err));
        expect(waitIdleBounded(mgr));
        expect(waitUntil([&] { return mgr.hasCompletions(); }));
        expect(wakeCount == 1);
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);
            expect(batch[0].m_info.m_detail.find("exception: runner-boom") != std::string::npos);
            expect(batch[0].m_result == nullptr);
        }
    };

#ifdef _WIN32
    // ======================= 真实 Windows 进程 =======================

    "BS-10 真实 echo 后台任务：launch 快返→Completed exit0 stdout"_test = [] {
        CLFBackgroundShellManager mgr(baseOpts());
        std::string id, err;
        const auto t0 = std::chrono::steady_clock::now();
        expect(mgr.launch("echo CLF_BG_OK", "", id, err));
        const auto launchMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(launchMs < 500);
        expect(waitIdleBounded(mgr, 5000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            expect(batch[0].m_info.m_detail == std::string("exit 0"));
            expect(batch[0].m_result != nullptr);
            if (batch[0].m_result) {
                expect(batch[0].m_result->m_stdout.find("CLF_BG_OK") != std::string::npos);
                expect(batch[0].m_result->m_exitCode == 0);
            }
        }
    };

    "BS-11 真实非零退出：exit 7 → Completed detail exit 7 + exitCode 7"_test = [] {
        CLFBackgroundShellManager mgr(baseOpts());
        std::string id, err;
        expect(mgr.launch("exit /b 7", "", id, err));
        expect(waitIdleBounded(mgr, 5000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            expect(batch[0].m_info.m_detail == std::string("exit 7"));
            if (batch[0].m_result) expect(batch[0].m_result->m_exitCode == 7);
        }
    };

    "BS-12/13 真实长 ping：cancel 快速收尾、终态 Cancelled 无通知；随后新任务成功"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_cancel_"};
        const std::string sentinel = dir.string() + "\\sentinel.txt";
        CLFBackgroundShellManager mgr(baseOpts());
        std::atomic<int> wakeCount{0};
        mgr.setWakeCallback([&] { ++wakeCount; });
        const std::string cmd = "ping -n 15 127.0.0.1 >nul & echo DONE> " + sentinel;
        std::string id, err;
        expect(mgr.launch(cmd, "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 1; }));
        std::this_thread::sleep_for(200ms);
        const auto t0 = std::chrono::steady_clock::now();
        expect(mgr.cancel(id, "kill"));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }, 3000));
        const auto cancelMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(cancelMs < 3000);
        expect(mgr.takeCompletions().empty());
        expect(wakeCount == 0);
        std::this_thread::sleep_for(300ms);
        expect(!std::filesystem::exists(std::filesystem::u8path(sentinel)));

        // BS-13：同 manager 取消后立即可再启动
        std::string id2, err2;
        expect(mgr.launch("echo AGAIN_OK", "", id2, err2));
        expect(id2 != id);
        expect(waitIdleBounded(mgr, 5000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            if (batch[0].m_result) expect(batch[0].m_result->m_stdout.find("AGAIN_OK") != std::string::npos);
        }
    };

    "BS-14 真实超时：maxRuntime=1s → Failed timeout after 1s"_test = [] {
        CLFBackgroundShellOptions o = baseOpts();
        o.m_maxRuntimeSec = 1;
        CLFBackgroundShellManager mgr(o);
        std::string id, err;
        expect(mgr.launch("ping -n 20 127.0.0.1 >nul", "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }, 5000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Failed);
            expect(batch[0].m_info.m_detail.find("timeout after 1s") != std::string::npos);
            if (batch[0].m_result) expect(batch[0].m_result->m_timedOut);
        }
    };

    "BS-15 真实 maxActive=1：并发第二个被拒；取消后可再启动"_test = [] {
        CLFBackgroundShellOptions o = baseOpts();
        o.m_maxActive = 1;
        CLFBackgroundShellManager mgr(o);
        std::string id, err;
        expect(mgr.launch("ping -n 15 127.0.0.1 >nul", "", id, err));
        std::string id2, err2;
        expect(!mgr.launch("echo no", "", id2, err2));
        expect(err2.find("并发上限") != std::string::npos);
        expect(mgr.cancel(id, "kill"));
        expect(waitUntil([&] { return mgr.activeCount() == 0; }, 3000));
        mgr.takeCompletions();
        std::string id3, err3;
        expect(mgr.launch("echo AFTER_CANCEL", "", id3, err3));
        expect(waitIdleBounded(mgr, 5000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
    };

    "BS-16 真实大输出：outputBytes=4096 → truncated、头尾保留、总长有界"_test = [] {
        CLFBackgroundShellOptions o = baseOpts();
        o.m_maxOutputBytes = 4096;
        CLFBackgroundShellManager mgr(o);
        std::string id, err;
        expect(mgr.launch("for /l %i in (1,1,3000) do @echo CLF_BG_LINE_%i_xxxxxxxxxxxxxxxx", "", id, err));
        expect(waitIdleBounded(mgr, 10000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            if (batch[0].m_result) {
                expect(batch[0].m_result->m_truncated);
                const std::string& out = batch[0].m_result->m_stdout;
                expect(out.find("中间输出省略") != std::string::npos);
                expect(out.find("CLF_BG_LINE_1_") != std::string::npos);
                expect(out.find("CLF_BG_LINE_3000_") != std::string::npos);
                expect(out.size() < 10000_ul);
                expect(formatBackgroundJobNotice(batch[0]).find("truncated=\"true\"") != std::string::npos);
            }
        }
    };

    "BS-17 真实长 ping + cancelAllAndJoin(\"exit\")：快速、无哨兵、幂等"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_exit_"};
        const std::string sentinel = dir.string() + "\\exit_sentinel.txt";
        CLFBackgroundShellManager mgr(baseOpts());
        const std::string cmd = "ping -n 15 127.0.0.1 >nul & echo DONE> " + sentinel;
        std::string id, err;
        expect(mgr.launch(cmd, "", id, err));
        expect(waitUntil([&] { return mgr.activeCount() == 1; }));
        std::this_thread::sleep_for(150ms);
        const auto t0 = std::chrono::steady_clock::now();
        mgr.cancelAllAndJoin("exit");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(ms < 3000);
        expect(mgr.activeCount() == 0);
        expect(mgr.takeCompletions().empty());
        std::this_thread::sleep_for(250ms);
        expect(!std::filesystem::exists(std::filesystem::u8path(sentinel)));
        mgr.cancelAllAndJoin("exit");   // 幂等
    };

    "BS-18 真实 stderr：echo ERR 1>&2 & exit /b 2 → Completed exit2 + stderr"_test = [] {
        CLFBackgroundShellManager mgr(baseOpts());
        std::string id, err;
        expect(mgr.launch("echo ERR 1>&2 & exit /b 2", "", id, err));
        expect(waitIdleBounded(mgr, 5000));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) {
            expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
            expect(batch[0].m_info.m_detail == std::string("exit 2"));
            if (batch[0].m_result) {
                expect(batch[0].m_result->m_stderr.find("ERR") != std::string::npos);
                expect(batch[0].m_result->m_exitCode == 2);
            }
        }
    };
#endif

    // ======================= 落盘 / 对账（BP） =======================

    "BP-01 背景任务 launch/finish 行序列化字段"_test = [] {
        const std::string launch = CLFMessageCodec::serializeBackgroundJobLaunchLine(
            "job-12345678", "标题\nlabel", "echo hi", "sub dir", "2026-12-16 11:00:00");
        const auto lj = nlohmann::json::parse(launch);
        expect(lj["type"] == "background_job_launch");
        expect(lj["ts"] == "2026-12-16 11:00:00");
        expect(lj["taskId"] == "job-12345678");
        expect(lj["label"] == "标题\nlabel");
        expect(lj["command"] == "echo hi");
        expect(lj["cwd"] == "sub dir");
        const std::string finish = CLFMessageCodec::serializeBackgroundJobFinishLine(
            "job-12345678", "completed", 0, 1234, "exit 0", "2026-12-16 11:00:01");
        const auto fj = nlohmann::json::parse(finish);
        expect(fj["type"] == "background_job_finish");
        expect(fj["taskId"] == "job-12345678");
        expect(fj["status"] == "completed");
        expect(fj["exitCode"] == 0);
        expect(fj["durationMs"] == 1234);
        expect(fj["detail"] == "exit 0");
        expect(fj["ts"] == "2026-12-16 11:00:01");
        expect(!fj.contains("stdout"));
        expect(!fj.contains("stderr"));
    };

    "BP-02～05 reconcile：孤儿 interrupted / 已结束未送达 / cancelled 静默 / 已交付静默 / 坏行忽略"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_recon_"};
        const std::string path = dir.string() + "\\s.jsonl";
        // 1) launch only -> interrupted
        writeLine(path, CLFMessageCodec::serializeBackgroundJobLaunchLine(
            "job-11111111", "orphan-task", "ping ...", "", "t0"));
        // 2) launch + finish(completed) -> ended-not-delivered
        writeLine(path, CLFMessageCodec::serializeBackgroundJobLaunchLine(
            "job-22222222", "done-task", "echo", "", "t0"));
        writeLine(path, CLFMessageCodec::serializeBackgroundJobFinishLine(
            "job-22222222", "completed", 0, 1000, "exit 0", "t1"));
        // 3) cancelled -> silent
        writeLine(path, CLFMessageCodec::serializeBackgroundJobLaunchLine(
            "job-33333333", "cancel-task", "ping", "", "t0"));
        writeLine(path, CLFMessageCodec::serializeBackgroundJobFinishLine(
            "job-33333333", "cancelled", -1, 500, "cancelled(kill)", "t1"));
        // 4) delivered -> silent
        writeLine(path, CLFMessageCodec::serializeBackgroundJobLaunchLine(
            "job-44444444", "delivered-task", "echo", "", "t0"));
        writeLine(path, CLFMessageCodec::serializeBackgroundJobFinishLine(
            "job-44444444", "completed", 0, 200, "exit 0", "t1"));
        {
            CLFMessage m;
            m.m_role = "user";
            m.m_content = "后台通知正文";
            m.m_subtype = "background-job-notice";
            m.m_taskId = "job-44444444";
            writeLine(path, CLFMessageCodec::serializeTurnLine({m}, "t2", nullptr, "turn-1"));
        }
        // garbage / torn / finish without launch / bad status
        writeLine(path, "not json at all");
        writeLine(path, "{\"type\":\"background_job_finish\",\"taskId\":\"job-99999999\",\"status\":\"completed\"}");
        writeLine(path, CLFMessageCodec::serializeBackgroundJobLaunchLine("job-55555555", "bad-status", "x", "", "t0"));
        writeLine(path, CLFMessageCodec::serializeBackgroundJobFinishLine("job-55555555", "weird", -1, 1, "", "t1"));

        std::atomic<int> wakeCount{0};
        CLFBackgroundShellManager mgr(baseOpts());
        mgr.setWakeCallback([&] { ++wakeCount; });
        const auto got = mgr.reconcileSession(path);
        expect(got.size() == 2_ul);
        bool sawOrphan = false, sawEnded = false;
        for (const auto& n : got) {
            if (n.m_taskId == "job-11111111") {
                sawOrphan = true;
                expect(n.m_text.find("运行期中断，结果不可信") != std::string::npos);
                expect(n.m_text.find("orphan-task") != std::string::npos);
            }
            if (n.m_taskId == "job-22222222") {
                sawEnded = true;
                expect(n.m_text.find("已结束但结果未送达") != std::string::npos);
                expect(n.m_text.find("输出不可恢复") != std::string::npos);
                expect(n.m_text.find("exit 0") != std::string::npos);
            }
            expect(n.m_taskId != "job-33333333");
            expect(n.m_taskId != "job-44444444");
            expect(n.m_taskId != "job-55555555");
        }
        expect(sawOrphan);
        expect(sawEnded);
        expect(wakeCount == 0);   // 对账不触发唤醒
        const auto recovered = mgr.takeRecoveredNotices();
        expect(recovered.size() == 2_ul);
        expect(mgr.takeRecoveredNotices().empty());
        // 再次 reconcile 仍返回（未注入前）但已交付项仍静默；本轮只检查无崩溃、仍为 2
        const auto again = mgr.reconcileSession(path);
        expect(again.size() == 2_ul);
        mgr.discardCompletions();
    };

    "BP-06 落盘先于 work/入队/wake；launch→finish 行内容与顺序"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_persist_"};
        const std::string path = dir.string() + "\\parent.jsonl";
        std::atomic<bool> launchSeenBeforeWork{false};
        std::atomic<bool> wakeSawFinish{false};
        std::atomic<int> wakeCount{0};
        CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
            const auto lines = readLines(path);
            launchSeenBeforeWork = !lines.empty() && lines.back().value("type", "") == "background_job_launch";
            return makeResult(0, "persist-output");
        });
        mgr.setSessionFileGetter([&] { return path; });
        mgr.setWakeCallback([&] {
            const auto lines = readLines(path);
            wakeSawFinish = !lines.empty() && lines.back().value("type", "") == "background_job_finish";
            ++wakeCount;   // 发布标志之后再通知等待者（wakeCount acquire/release）
        });
        std::string id, err;
        expect(mgr.launch("echo persist", "", id, err));
        expect(waitUntil([&] { return wakeCount.load() == 1; }));
        expect(launchSeenBeforeWork.load());
        expect(wakeSawFinish.load());
        const auto lines = readLines(path);
        expect(lines.size() == 2_ul);
        if (lines.size() == 2_ul) {
            expect(lines[0]["type"] == "background_job_launch");
            expect(lines[0]["taskId"] == id);
            expect(lines[0]["label"] == std::string("echo persist"));
            expect(lines[0]["command"] == std::string("echo persist"));
            expect(lines[1]["type"] == "background_job_finish");
            expect(lines[1]["taskId"] == id);
            expect(lines[1]["status"] == "completed");
            expect(lines[1]["exitCode"] == 0);
            expect(lines[1]["detail"] == std::string("exit 0"));
        }
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
    };

    "BP-07 落盘失败仅 warn 不影响完成/入队/wake；无会话文件跳过"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_persistfail_"};
        std::atomic<int> wakeCount{0};
        CLFBackgroundShellManager mgr(baseOpts(), [](const CLFExecSpec&, const std::function<bool()>&) {
            return makeResult(0, "ok");
        });
        mgr.setSessionFileGetter([&] { return dir.string(); });   // 目录路径 → 追加必失败
        mgr.setWakeCallback([&] { ++wakeCount; });
        std::string id, err;
        expect(mgr.launch("echo failing-persist", "", id, err));
        expect(waitUntil([&] { return wakeCount == 1; }));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);

        CLFBackgroundShellManager mgr2(baseOpts(), [](const CLFExecSpec&, const std::function<bool()>&) {
            return makeResult(0, "ok2");
        });
        std::string id2, err2;
        expect(mgr2.launch("echo no-file", "", id2, err2));
        expect(waitIdleBounded(mgr2));
        expect(mgr2.takeCompletions().size() == 1_ul);
    };

    "BP-08 捕获 launch 时父文件：之后 getter 改 B 仍写 A；B 不污染"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_parent_"};
        const std::string pathA = dir.string() + "\\A.jsonl";
        const std::string pathB = dir.string() + "\\B.jsonl";
        std::string current = pathA;
        std::atomic<bool> release{false};
        std::atomic<bool> started{false};
        CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
            started = true;
            while (!release.load()) std::this_thread::sleep_for(1ms);
            return makeResult(0, "captured");
        });
        mgr.setSessionFileGetter([&] { return current; });
        std::string id, err;
        expect(mgr.launch("echo capture", "", id, err));
        expect(waitUntil([&] { return started.load(); }));
        current = pathB;
        release = true;
        expect(waitIdleBounded(mgr));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        const auto linesA = readLines(pathA);
        expect(linesA.size() == 2_ul);
        if (linesA.size() == 2_ul) {
            expect(linesA[0]["type"] == "background_job_launch");
            expect(linesA[1]["type"] == "background_job_finish");
            expect(linesA[1]["taskId"] == id);
        }
        expect(!std::filesystem::exists(std::filesystem::u8path(pathB)));
    };

    "BP-10 旧会话文件无 background_job_* 行 → reconcile 空、不崩"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_bg_old_"};
        const std::string path = dir.string() + "\\old.jsonl";
        {
            CLFMessage m;
            m.m_role = "user"; m.m_content = "旧消息";
            writeLine(path, CLFMessageCodec::serializeTurnLine({m}, "t0", nullptr, "turn-1"));
        }
        CLFBackgroundShellManager mgr(baseOpts());
        expect(mgr.reconcileSession(path).empty());
        expect(mgr.reconcileSession(dir.string() + "\\missing.jsonl").empty());
        expect(mgr.takeRecoveredNotices().empty());
    };

    "BR-Q 通知队列状态机：pending→inflight→committed/retry≤2→drop；clear；新 pending 不丢 inflight"_test = [] {
        using CLF::CLFCore::CLFBackgroundNoticeQueue;
        CLFBackgroundNoticeQueue q;
        expect(!q.hasPending());
        expect(!q.hasInflight());
        expect(q.beginTurn().empty());
        q.addPending({{"job-11111111", "one"}, {"job-22222222", "two"}});
        expect(q.pendingCount() == 2_ul);
        auto first = q.beginTurn();
        expect(first.size() == 2_ul);
        expect(q.pendingCount() == 0);
        expect(q.hasInflight());
        expect(q.completeTurn(true) == CLFBackgroundNoticeQueue::TurnEnd::Committed);
        expect(!q.hasInflight());
        expect(q.retryCount() == 0);
        expect(q.beginTurn().empty());

        // uncommitted：requeue 最多 2 次，第 3 次 drop
        q.addPending({{"job-33333333", "retry-me"}});
        expect(q.beginTurn().size() == 1_ul);
        expect(q.completeTurn(false) == CLFBackgroundNoticeQueue::TurnEnd::Requeued);
        expect(q.pendingCount() == 1_ul);
        expect(q.retryCount() == 1);
        expect(!q.hasInflight());
        expect(q.beginTurn().size() == 1_ul);
        expect(q.completeTurn(false) == CLFBackgroundNoticeQueue::TurnEnd::Requeued);
        expect(q.retryCount() == 2);
        expect(q.pendingCount() == 1_ul);
        expect(q.beginTurn().size() == 1_ul);
        expect(q.completeTurn(false) == CLFBackgroundNoticeQueue::TurnEnd::Dropped);
        expect(q.pendingCount() == 0);
        expect(!q.hasInflight());
        expect(q.retryCount() == 0);

        // committed 后重试计数清零
        q.addPending({{"job-44444444", "ok"}});
        (void)q.beginTurn();
        expect(q.completeTurn(false) == CLFBackgroundNoticeQueue::TurnEnd::Requeued);
        expect(q.retryCount() == 1);
        (void)q.beginTurn();
        expect(q.completeTurn(true) == CLFBackgroundNoticeQueue::TurnEnd::Committed);
        expect(q.retryCount() == 0);
        expect(!q.hasPending());

        // clear 清空 pending/inflight/retry
        q.addPending({{"job-55555555", "drop-me"}});
        (void)q.beginTurn();
        expect(q.completeTurn(false) == CLFBackgroundNoticeQueue::TurnEnd::Requeued);
        q.addPending({{"job-66666666", "new"}});
        expect(q.pendingCount() == 2_ul);
        expect(q.hasInflight() == false);
        q.clear();
        expect(!q.hasPending());
        expect(!q.hasInflight());
        expect(q.retryCount() == 0);
    };

    "BC-01/02 工具注册与参数校验：null 不注册、非空恰一个 Command/独占；非法参数全拒绝零启动"_test = [] {
        CLF::CLFCore::CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key";
        cfg.m_modelName = "test-model";
        CLF::CLFCore::CLFAgentLoop agent(cfg);
        const size_t before = agent.getTools().size();
        CLF::CLFTools::registerBackgroundShellTools(agent, nullptr);
        expect(agent.getTools().size() == before);

        CLFBackgroundShellOptions o = baseOpts();
        std::atomic<int> runnerCalls{0};
        CLFBackgroundShellManager mgr(o, [&](const CLFExecSpec&, const std::function<bool()>&) {
            ++runnerCalls;
            return makeResult(0, "ok");
        });
        CLF::CLFTools::registerBackgroundShellTools(agent, &mgr);
        expect(agent.getTools().size() == before + static_cast<size_t>(1));
        const auto* tool = findTool(agent, "run_command_background");
        expect(tool != nullptr);
        if (!tool) return;
        expect(tool->m_risk == CLF::CLFCore::CLFToolRisk::Command);
        expect(!tool->m_concludesTurn);
        expect(!tool->m_isConcurrencySafe);   // 独占 fail-closed
        expect(tool->m_description.find("后台") != std::string::npos);
        expect(tool->m_description.find("不等待结束") != std::string::npos);
        expect(tool->m_description.find("不要轮询") != std::string::npos);
        expect(tool->m_description.find("execute_command") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"command\"") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"cwd\"") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"additionalProperties\": false") != std::string::npos);
        expect(tool->m_parametersSchema.find("\"required\": [\"command\"]") != std::string::npos);

        const std::vector<std::string> badArgs = {
            "", "not-json", "[]", "{}", R"({"command":""})", R"({"command":"   \t"})",
            R"({"command":123})", R"({"command":"echo x","cwd":123})",
            R"({"command":"echo x","bogus":1})", R"({"command":"echo x","cwd":"../outside"})"
        };
        for (const auto& a : badArgs) {
            const auto out = tool->m_handler(a);
            nlohmann::json j;
            try { j = nlohmann::json::parse(out); } catch (...) { expect(false) << "bad json output: " << out; continue; }
            expect(j.value("success", true) == false);
            expect(!j.value("error", "").empty());
        }
        expect(mgr.activeCount() == 0);
        expect(runnerCalls.load() == 0);
    };

    "BC-03 handler 成功回执立即返回（fake 门控）；返回 taskId/content；随后完成可 take"_test = [] {
        CLF::CLFCore::CLFAgentConfig cfg;
        cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model";
        CLF::CLFCore::CLFAgentLoop agent(cfg);
        std::atomic<bool> release{false};
        std::atomic<bool> started{false};
        CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
            started = true;
            while (!release.load()) std::this_thread::sleep_for(1ms);
            return makeResult(0, "receipt-run");
        });
        CLF::CLFTools::registerBackgroundShellTools(agent, &mgr);
        const auto* tool = findTool(agent, "run_command_background");
        expect(tool != nullptr);
        if (!tool) return;
        const auto t0 = std::chrono::steady_clock::now();
        const std::string out = tool->m_handler(R"({"command":"echo receipt"})");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        expect(ms < 500);
        const auto j = nlohmann::json::parse(out);
        expect(j.value("success", false));
        const std::string taskId = j.value("taskId", "");
        expect(taskId.size() == 12_ul);
        expect(taskId.compare(0, 4, "job-") == 0);
        expect(j.value("content", "").find(taskId) != std::string::npos);
        expect(j.value("content", "").find("started background command") != std::string::npos);
        expect(mgr.activeCount() == 1);
        expect(waitUntil([&] { return started.load(); }));
        expect(!mgr.hasCompletions());   // 门控中还没完成
        release = true;
        expect(waitIdleBounded(mgr));
        auto batch = mgr.takeCompletions();
        expect(batch.size() == 1_ul);
        if (batch.size() == 1_ul) expect(batch[0].m_info.m_taskId == taskId);
    };

    "BC-04 安全门：Analyze blocked 零启动；Edit 确认拒绝零启动、允许后启动；确认回调计数"_test = [] {
        auto pushTwo = [](QueueHttp& mock, const std::string& args) {
            CLF::CLFNetwork::CLFHttpResponse r1;
            r1.m_statusCode = 200;
            r1.m_body = bgToolCallBody("call_bg_1", args);
            mock.m_sync.push_back(r1);
            CLF::CLFNetwork::CLFHttpResponse r2;
            r2.m_statusCode = 200;
            r2.m_body = stopBody("final");
            mock.m_sync.push_back(r2);
        };
        {
            auto mock = std::make_shared<QueueHttp>();
            CLF::CLFCore::CLFAgentConfig cfg;
            cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_securityMode = "analyze";
            CLF::CLFCore::CLFAgentLoop agent(cfg, mock);
            std::atomic<int> runnerCalls{0};
            CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
                ++runnerCalls; return makeResult(0);
            });
            CLF::CLFTools::registerBackgroundShellTools(agent, &mgr);
            pushTwo(*mock, R"({"command":"echo blocked"})");
            CLF::CLFCore::CLFTurnInput in; in.m_text = "go";
            const auto out = agent.runTurnEx(in);
            expect(out.m_status == CLF::CLFCore::CLFTurnOutcome::Status::Completed);
            expect(runnerCalls.load() == 0);
            expect(mgr.activeCount() == 0);
        }
        {
            auto mock = std::make_shared<QueueHttp>();
            CLF::CLFCore::CLFAgentConfig cfg;
            cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_securityMode = "edit";
            CLF::CLFCore::CLFAgentLoop agent(cfg, mock);
            std::atomic<int> runnerCalls{0};
            std::atomic<int> confirmCalls{0};
            CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
                ++runnerCalls; return makeResult(0);
            });
            CLF::CLFTools::registerBackgroundShellTools(agent, &mgr);
            agent.setConfirmCallback([&](const std::string&) { ++confirmCalls; return false; });
            pushTwo(*mock, R"({"command":"echo denied"})");
            CLF::CLFCore::CLFTurnInput in; in.m_text = "go";
            const auto out = agent.runTurnEx(in);
            expect(out.m_status == CLF::CLFCore::CLFTurnOutcome::Status::Completed);
            expect(confirmCalls.load() == 1);
            expect(runnerCalls.load() == 0);
            expect(mgr.activeCount() == 0);
        }
        {
            auto mock = std::make_shared<QueueHttp>();
            CLF::CLFCore::CLFAgentConfig cfg;
            cfg.m_apiKey = "test-key"; cfg.m_modelName = "test-model"; cfg.m_securityMode = "edit";
            CLF::CLFCore::CLFAgentLoop agent(cfg, mock);
            std::atomic<int> runnerCalls{0};
            std::atomic<int> confirmCalls{0};
            CLFBackgroundShellManager mgr(baseOpts(), [&](const CLFExecSpec&, const std::function<bool()>&) {
                ++runnerCalls; return makeResult(0, "allowed");
            });
            CLF::CLFTools::registerBackgroundShellTools(agent, &mgr);
            agent.setConfirmCallback([&](const std::string&) { ++confirmCalls; return true; });
            pushTwo(*mock, R"({"command":"echo allowed"})");
            CLF::CLFCore::CLFTurnInput in; in.m_text = "go";
            const auto out = agent.runTurnEx(in);
            expect(out.m_status == CLF::CLFCore::CLFTurnOutcome::Status::Completed);
            expect(confirmCalls.load() == 1);
            expect(runnerCalls.load() == 1);
            expect(waitIdleBounded(mgr));
            auto batch = mgr.takeCompletions();
            expect(batch.size() == 1_ul);
            if (batch.size() == 1_ul) expect(batch[0].m_info.m_status == CLFAsyncTaskStatus::Completed);
        }
    };
};

int main() {
    CLF::CLFCore::CLFLogger::instance().warn("qa_CLFBackgroundShell start");
}
