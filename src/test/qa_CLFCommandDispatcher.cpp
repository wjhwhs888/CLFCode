// qa_CLFCommandDispatcher.cpp — 命令注册表查询与 /help 同源测试（M 系列）
// 覆盖：matchingCommands 前缀语义 + /help 动态生成（唯一维护钉）
// 设计文档：设计-命令候选面板与唯一维护.md §五

#include <boost/ut.hpp>
#include <atomic>
#include <chrono>
#include <future>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "CLFTestTempDir.hpp"
#include "CLFCore/CLFAgentLoop.hpp"
#include "CLFCore/CLFBackgroundShellManager.hpp"
#include "CLFCore/CLFComputerUseManager.hpp"
#include "CLFCore/CLFMessageCodec.hpp"
#include "CLFCore/CLFSessionFileCtx.hpp"
#include "CLFCore/CLFSessionManager.hpp"
#include "CLFNetwork/CLFHttpClient.hpp"
#include "CLFTypes/ICLFOutput.hpp"
#include "CLFTUI/CLFCommandDispatcher.hpp"
#include "CLFTUI/CLFAsyncSubmit.hpp"

using namespace boost::ut;
using CLF::CLFCore::CLFAgentLoop;
using CLF::CLFCore::CLFAgentConfig;
using CLF::CLFNetwork::ICLFHttpClient;
using CLF::CLFNetwork::CLFHttpResponse;
using CLF::CLFTypes::ICLFOutput;
using CLF::CLFTUI::CLFCommandDispatcher;

namespace {

// 最小 Mock HTTP：命令测试不发起网络，调用即失败（qa_CLFAgentLoop 版裁剪）
class MockHttpClient : public ICLFHttpClient {
public:
    void setTimeout(int) override {}
    void abort() override {}
    CLFHttpResponse postJson(const std::string&, const std::string&) override {
        throw std::runtime_error("MockHttpClient: network not expected in command tests");
    }
    CLFHttpResponse postJsonStream(
        const std::string&, const std::string&,
        std::function<void(const std::string&)>) override {
        throw std::runtime_error("MockHttpClient: network not expected in command tests");
    }
};

// 记录 emitContent 的 Output（其余通道空实现）
class MockOutput : public ICLFOutput {
public:
    std::vector<std::string> contents;

    void emitContent(const std::string& t) override { contents.push_back(t); }
    void emitRaw(const std::string&) override {}
    void emitStyledLine(const std::string&, LineStyle) override {}
    void setStatus(const std::string&, int, int) override {}
    void setStatusTextOnly(const std::string&) override {}
    bool confirm(const std::string&) override { return false; }
    void onInterrupt(std::function<void()>) override {}
    void showProgress(const std::vector<std::string>&) override {}
    void finishProgress(const std::string&) override {}
    void emitError(const std::string&) override {}
    void appendThinking(const std::string&) override {}
    void clearThinking() override {}
    void setStatusKind(StatusKind) override {}
    void showFoldedBlock(const std::string&,
                         const std::vector<std::string>&) override {}

    // 全部输出拼接（/help 单次 emitContent 的大段文本检索用）
    std::string joined() const {
        std::string all;
        for (const auto& c : contents) all += c;
        return all;
    }
};

// 组装 fixture。成员声明序 = 构造序，逆序析构——dispatcher 持 agent 引用
// 且先于 agent 析构，生命周期安全（dispatcher 构造时批量注册 14 内置命令）
struct CmdSetup {
    std::shared_ptr<MockHttpClient> mock;
    std::unique_ptr<CLFAgentLoop> agent;
    MockOutput output;
    std::unique_ptr<CLFCommandDispatcher> dispatcher;

    CmdSetup()
        : mock(std::make_shared<MockHttpClient>())
        , agent([&] {
            CLFAgentConfig c;
            c.m_apiKey    = "test-key";
            c.m_modelName = "test-model";
            return std::make_unique<CLFAgentLoop>(c, mock);
        }())
        , output()
        , dispatcher(std::make_unique<CLFCommandDispatcher>(
              *agent, "test-hist", &output, []{})) {}
};

// 注册序全集（registerBuiltinCommands 顺序钉——防误删命令，
// qa_CLFConfigLoader 26 字段先例）
const std::vector<std::string> kAllCommands = {
"/exit", "/help", "/clear", "/background", "/subagent", "/tasks", "/plugin", "/model", "/vision", "/computer", "/mode",
    "/config", "/context", "/skill", "/history", "/resume", "/init", "/version",
};

} // namespace

suite<"CLFCommandDispatcher"> cmdSuite = [] {
    "M1 空前缀匹配全部（纯前缀语义；UI 层空串不调查询）"_test = [] {
        CmdSetup s;
        expect(s.dispatcher->matchingCommands("").size() == kAllCommands.size());
    };

    "M2 单斜杠返回全量（注册序名字全集钉）"_test = [] {
        CmdSetup s;
        const auto matches = s.dispatcher->matchingCommands("/");
        expect(matches.size() == kAllCommands.size());
        for (size_t i = 0; i < kAllCommands.size(); ++i) {
            expect(matches[i]->m_name == kAllCommands[i]);
        }
    };

    "M3 /c 前缀过滤（注册序）"_test = [] {
        CmdSetup s;
        const auto matches = s.dispatcher->matchingCommands("/c");
        expect(matches.size() == 4u);
        expect(matches[0]->m_name == "/clear");
        expect(matches[1]->m_name == "/computer");
        expect(matches[2]->m_name == "/config");
        expect(matches[3]->m_name == "/context");
    };

    "M4 /plug 长前缀唯一命中"_test = [] {
        CmdSetup s;
        const auto matches = s.dispatcher->matchingCommands("/plug");
        expect(matches.size() == 1u);
        expect(matches[0]->m_name == "/plugin");
    };

    "M5 /x 无匹配返回空"_test = [] {
        CmdSetup s;
        expect(s.dispatcher->matchingCommands("/x").empty());
    };

    "M9 quiesce busy 语义（中断回归钉，2026-09-23）：busyChecker 转态即时生效"_test = [] {
        // 中断 × /plugin unload quiesce（设计-中断时效性 §13.5 用户"这个确实
        // 需要"）：中断使回合提前结束 → asyncSubmit busy 在 worker 线程尾
        // 无条件转 false（CLFAsyncSubmit:25）→ unload 判定窗口放行。
        // 钉住 dispatcher.busy() 的转发即时性——不缓存 busy 值（"异步提交
        // 自拒"实抓教训，2.2c：busy 判定必须实时查询）
        CmdSetup s;
        bool busy = true;   // 模拟回合执行中（asyncSubmit 提交态）
        s.dispatcher->setBusyChecker([&busy] { return busy; });
        expect(s.dispatcher->busy());
        busy = false;       // 模拟中断后回合结束（worker 线程尾置 false）
        expect(!s.dispatcher->busy());
    };

    "M6 /exit 精确名也走前缀路径"_test = [] {
        CmdSetup s;
        const auto matches = s.dispatcher->matchingCommands("/exit");
        expect(matches.size() == 1u);
        expect(matches[0]->m_name == "/exit");
    };

    "M7 含空格零匹配（纯前缀语义；空格收起在 ReplView 判定层）"_test = [] {
        CmdSetup s;
        expect(s.dispatcher->matchingCommands("/model x").empty());
    };

    "M8 /help 与注册表同源（唯一维护钉：描述漂移清零）"_test = [] {
        CmdSetup s;
        expect(s.dispatcher->handle("/help"));
        const std::string help = s.output.joined();
        // 14 个命令名各出现（命令段动态生成自注册表）
        for (const auto& name : kAllCommands) {
            expect(help.find(name) != std::string::npos)
                << "help 缺少命令: " << name;
        }
        // 描述 = 注册表版本（漂移处以注册表为准）
        expect(help.find("插件管理 /plugin [list|load|unload|reload <名>]")
               != std::string::npos);
        // 新 rich 快捷键可发现性：Ctrl+O 详情 / F2 活动任务（本批补 F2 文案测试；
        // 真机截图仅到命令段，未视觉确认快捷键段，但 /help 实际文本由此断言覆盖）。
        expect(help.find("详情        ctrl+o（rich 视图切换紧凑/详细 transcript）")
               != std::string::npos);
        expect(help.find("活动任务    F2（rich 查看/关闭正在运行的子代理与后台任务）")
               != std::string::npos);
        // 旧硬编码漂移文案不复存在
        expect(help.find("插件管理（list/load/unload/reload）")
               == std::string::npos);
    };

    "M10 /vision：显示/on/off 会话切换、不支持视觉仍开启但提示、非法参数不改状态"_test = [] {
        CmdSetup s;
        expect(!s.agent->isImageInputEnabled());
        expect(s.dispatcher->handle("/vision on"));
        expect(s.agent->isImageInputEnabled());
        expect(s.output.joined().find("图片输入已开启") != std::string::npos);
        expect(s.output.joined().find("会被跳过") != std::string::npos);
        expect(!s.agent->getConfig().m_imageInput);   // 只改会话开关，不改配置默认

        expect(s.dispatcher->handle("/vision"));
        const std::string status = s.output.joined();
        expect(status.find("当前模型: test-model") != std::string::npos);
        expect(status.find("模型视觉能力: 不支持") != std::string::npos);
        expect(status.find("会话开关: 开") != std::string::npos);
        expect(status.find("配置默认: 关") != std::string::npos);
        expect(status.find("/vision on | /vision off") != std::string::npos);

        expect(s.dispatcher->handle("/vision off"));
        expect(!s.agent->isImageInputEnabled());
        expect(s.output.joined().find("图片输入已关闭") != std::string::npos);

        s.agent->setImageInputEnabled(true);
        expect(s.dispatcher->handle("/vision bogus"));
        expect(s.agent->isImageInputEnabled());   // 非法参数不改状态
        expect(s.output.joined().find("未知参数") != std::string::npos);
    };

    "M11 /computer：未装配提示；Manager默认Disabled状态/非法参数/未解锁on失败CUA_DISABLED；不崩溃"_test = [] {
        CmdSetup s;
        expect(s.dispatcher->handle("/computer status"));
        expect(s.output.joined().find("未装配") != std::string::npos);
        expect(s.output.joined().find("computer_use.enabled=true") != std::string::npos);
        s.output.contents.clear();
        expect(s.dispatcher->handle("/help"));
        const std::string help = s.output.joined();
        expect(help.find("/computer") != std::string::npos);
        expect(help.find("● 电脑自动操作（CUA）") != std::string::npos);
        expect(help.find("computer_use.enabled=true") != std::string::npos);
        expect(help.find("/computer on") != std::string::npos &&
               help.find("/computer off") != std::string::npos &&
               help.find("/computer status") != std::string::npos);
        expect(help.find("computer_list_windows") != std::string::npos &&
               help.find("computer_screenshot") != std::string::npos &&
               help.find("computer_click") != std::string::npos &&
               help.find("computer_scroll") != std::string::npos &&
               help.find("computer_type_text") != std::string::npos &&
               help.find("computer_press_key") != std::string::npos);
        expect(help.find("dispatched_unverified") != std::string::npos);
        expect(help.find("F12") != std::string::npos &&
               help.find("CUA_CANCELLED") != std::string::npos &&
               help.find("不增加 denied、不拉黑 token") != std::string::npos);
        expect(help.find("CUA_ACCESS_DENIED") != std::string::npos);
        expect(help.find("密码、验证码或密钥") != std::string::npos);

        CLF::CLFCore::CLFComputerUseManager manager(std::shared_ptr<CLF::CLFCore::ICLFCuaBackend>{});
        s.agent->setComputerUseManager(&manager);
        s.output.contents.clear();
        expect(s.dispatcher->handle("/computer"));
        std::string text = s.output.joined();
        expect(text.find("状态: disabled") != std::string::npos);
        expect(text.find("观察: closed") != std::string::npos);
        expect(text.find("denied 0") != std::string::npos);
        expect(text.find("/computer on | /computer off | /computer status") != std::string::npos);

        s.output.contents.clear();
        expect(s.dispatcher->handle("/computer on"));
        text = s.output.joined();
        expect(text.find("无法开启") != std::string::npos);
        expect(text.find("CUA_DISABLED") != std::string::npos);
        expect(manager.state() == CLF::CLFCore::CLFComputerUseState::Disabled);
        expect(s.agent->getComputerUseManager() == &manager);

        s.output.contents.clear();
        expect(s.dispatcher->handle("/computer off"));
        expect(s.output.joined().find("已关闭") != std::string::npos);
        expect(manager.state() == CLF::CLFCore::CLFComputerUseState::Disabled);

        s.output.contents.clear();
        expect(s.dispatcher->handle("/computer bogus"));
        expect(s.output.joined().find("未知参数") != std::string::npos);
        expect(s.output.joined().find("/computer | /computer on") != std::string::npos);
    };

    "M12 /background：未装配提示、list 空/活跃、on/off、kill、bogus、/help 注册"_test = [] {
        CmdSetup s;
        expect(s.dispatcher->handle("/background list"));
        expect(s.output.joined().find("未装配") != std::string::npos);

        CLF::CLFCore::CLFBackgroundShellOptions opts;
        opts.m_maxActive = 4;
        std::atomic<bool> started{false};
        CLF::CLFCore::CLFBackgroundShellManager mgr(
            opts, [&](const CLF::CLFCore::CLFExecSpec&, const std::function<bool()>& cancel) {
                started = true;
                while (!cancel()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                CLF::CLFCore::CLFExecResult r;
                r.m_interrupted = true;
                r.m_errorKind = "interrupted";
                return r;
            });
        s.dispatcher->setBackgroundShellManager(&mgr);
        expect(s.dispatcher->backgroundShellManager() == &mgr);
        s.output.contents.clear();
        expect(s.dispatcher->handle("/background"));
        expect(s.output.joined().find("没有正在运行的后台任务") != std::string::npos);

        std::string id, err;
        expect(mgr.launch("echo bg-label", "", id, err));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!started.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        expect(started.load());
        s.output.contents.clear();
        expect(s.dispatcher->handle("/background list"));
        std::string text = s.output.joined();
        expect(text.find(id) != std::string::npos);
        expect(text.find("echo bg-label") != std::string::npos);
        expect(text.find("Running") != std::string::npos);

        s.output.contents.clear();
        expect(s.dispatcher->handle("/background off"));
        expect(!mgr.autoWake());
        expect(s.output.joined().find("关") != std::string::npos);
        s.output.contents.clear();
        expect(s.dispatcher->handle("/background on"));
        expect(mgr.autoWake());
        expect(s.output.joined().find("开") != std::string::npos);

        s.output.contents.clear();
        expect(s.dispatcher->handle("/background kill job-doesnotexist"));
        expect(s.output.joined().find("无法取消") != std::string::npos);
        s.output.contents.clear();
        expect(s.dispatcher->handle("/background bogus"));
        expect(s.output.joined().find("用法") != std::string::npos);
        expect(mgr.autoWake());   // bogus 不改状态

        s.output.contents.clear();
        expect(s.dispatcher->handle("/background kill " + id));
        expect(s.output.joined().find("已请求取消") != std::string::npos);
        mgr.waitForIdle();
        expect(mgr.activeCount() == 0);
        s.output.contents.clear();
        expect(s.dispatcher->handle("/background list"));
        expect(s.output.joined().find("没有正在运行的后台任务") != std::string::npos);

        s.output.contents.clear();
        expect(s.dispatcher->handle("/help"));
        expect(s.output.joined().find("/background") != std::string::npos);
        expect(s.output.joined().find("kill <id|all>") != std::string::npos);
    };

    "M13 BC-07 /clear /exit 取消并等待后台任务；/resume 无参数列表不取消"_test = [] {
        auto makeRunner = [](std::atomic<bool>& started) {
            return [&started](const CLF::CLFCore::CLFExecSpec&, const std::function<bool()>& cancel) {
                started = true;
                while (!cancel()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                CLF::CLFCore::CLFExecResult r;
                r.m_interrupted = true;
                r.m_errorKind = "interrupted";
                return r;
            };
        };
        {
            CmdSetup s;
            CLF::CLFCore::CLFBackgroundShellOptions o;
            std::atomic<bool> started{false};
            CLF::CLFCore::CLFBackgroundShellManager mgr(o, makeRunner(started));
            s.dispatcher->setBackgroundShellManager(&mgr);
            std::string id, err;
            expect(mgr.launch("echo clear-bg", "", id, err));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!started.load() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            expect(started.load());
            expect(s.dispatcher->handle("/clear"));
            expect(mgr.activeCount() == 0);
            expect(s.output.joined().find("新会话开始") != std::string::npos);
        }
        {
            CmdSetup s;
            CLF::CLFCore::CLFBackgroundShellOptions o;
            std::atomic<bool> started{false};
            CLF::CLFCore::CLFBackgroundShellManager mgr(o, makeRunner(started));
            s.dispatcher->setBackgroundShellManager(&mgr);
            std::string id, err;
            expect(mgr.launch("echo exit-bg", "", id, err));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!started.load() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            expect(started.load());
            expect(s.dispatcher->handle("/exit"));
            expect(mgr.activeCount() == 0);
            expect(s.agent->getActiveSessionFile().empty());
        }
        {
            CmdSetup s;
            CLF::CLFCore::CLFBackgroundShellOptions o;
            std::atomic<bool> started{false};
            CLF::CLFCore::CLFBackgroundShellManager mgr(o, makeRunner(started));
            s.dispatcher->setBackgroundShellManager(&mgr);
            std::string id, err;
            expect(mgr.launch("echo resume-list-bg", "", id, err));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!started.load() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            expect(started.load());
            expect(s.dispatcher->handle("/resume"));
            expect(mgr.activeCount() == 1);   // 无参数列表不取消
            mgr.cancelAllAndJoin("test");
            expect(mgr.activeCount() == 0);
        }
    };

    "M14 BC-07 /resume <n> 成功：先 cancelAllAndJoin；reconcile 的 deferred notices 可由 manager 取走"_test = [] {
        CLFTest::CLFTestTempDir dir{"clf_cmd_bg_resume_"};
        std::string sessionPath;
        {
            CLF::CLFCore::CLFSessionFileCtx ctx;
            ctx.setHistoryDir(dir.string());
            sessionPath = ctx.beginSessionFile("恢复测试", "test-model", {});
            expect(!sessionPath.empty());
            expect(CLF::CLFCore::CLFSessionManager::appendBackgroundJobLaunch(
                sessionPath,
                CLF::CLFCore::CLFMessageCodec::serializeBackgroundJobLaunchLine(
                    "job-abcdef12", "orphan-bg", "ping", "", "2026-12-16 10:00:00")));
        }
        CmdSetup s;
        s.dispatcher = std::make_unique<CLFCommandDispatcher>(
            *s.agent, dir.string(), &s.output, [] {});
        CLF::CLFCore::CLFBackgroundShellOptions o;
        std::atomic<bool> started{false};
        CLF::CLFCore::CLFBackgroundShellManager mgr(
            o, [&started](const CLF::CLFCore::CLFExecSpec&, const std::function<bool()>& cancel) {
                started = true;
                while (!cancel()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                CLF::CLFCore::CLFExecResult r;
                r.m_interrupted = true;
                r.m_errorKind = "interrupted";
                return r;
            });
        s.dispatcher->setBackgroundShellManager(&mgr);
        std::string id, err;
        expect(mgr.launch("echo resume-bg", "", id, err));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!started.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        expect(started.load());
        expect(s.dispatcher->handle("/resume 1"));
        expect(mgr.activeCount() == 0);
        const auto rec = mgr.takeRecoveredNotices();
        expect(rec.size() == 1_ul);
        if (rec.size() == 1_ul) {
            expect(rec[0].m_taskId == std::string("job-abcdef12"));
            expect(rec[0].m_text.find("运行期中断") != std::string::npos);
        }
    };

    "M15 BR-08 CLFAsyncSubmit::setOnIdle 在 m_submitting=false 之后调用、异常隔离、空安全"_test = [] {
        CLF::CLFTUI::CLFAsyncSubmit submit;
        std::promise<void> called;
        auto fut = called.get_future();
        std::atomic<bool> sawIdle{false};
        submit.setOnIdle([&] {
            sawIdle = !submit.busy();
            called.set_value();
        });
        submit.launch([] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); });
        expect(fut.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
        expect(sawIdle.load());
        submit.join();
        expect(!submit.busy());

        submit.setOnIdle([] { throw std::runtime_error("onidle-throw"); });
        submit.launch([] {});
        submit.join();   // 回调异常不得逸出/杀线程
        expect(!submit.busy());
        submit.setOnIdle(nullptr);
        submit.launch([] {});
        submit.join();
        expect(!submit.busy());
    };

    "M-TASKS /tasks：空态精确；9 active→排序前8+溢出/总计数不丢；重复只读不改快照；带参用法不查源"_test = [] {
        using CLF::CLFTypes::CLFActivityItem;
        using CLF::CLFTypes::CLFActivityKind;
        using CLF::CLFTypes::CLFActivityStatus;
        CmdSetup s;
        int providerCalls = 0;
        std::vector<CLFActivityItem> snapshot;
        s.dispatcher->setActivityProvider([&] { ++providerCalls; return snapshot; });

        expect(s.dispatcher->handle("/tasks"));
        expect(s.output.joined() == std::string("没有正在运行的任务\n"));
        expect(providerCalls == 1);
        expect(s.output.contents.size() == 1_ul);

        // 9 个 Running，startedAt 故意倒序；预期排序后 job-0..job-7 显示 + 溢出1。
        snapshot.clear();
        for (int i = 8; i >= 0; --i) {
            CLFActivityItem it;
            it.m_id = "id-" + std::to_string(i);
            it.m_kind = CLFActivityKind::Subagent;
            it.m_name = "job-" + std::to_string(i);
            it.m_status = CLFActivityStatus::Running;
            it.m_startedAtMs = 500000 + i * 1000;
            snapshot.push_back(it);
        }
        const auto original = snapshot;
        s.output.contents.clear();
        expect(s.dispatcher->handle("/tasks"));
        const std::string out = s.output.joined();
        expect(providerCalls == 2);
        expect(out.find("job-0 · 运行中") == 0_ul);
        expect(out.find("job-7 · 运行中") != std::string::npos);
        expect(out.find("job-8") == std::string::npos);   // 超出的项只在计数，不逐行
        expect(out.find("… 另有 1 项（/tasks）") != std::string::npos);
        expect(out.find('\n') != std::string::npos);
        // 只读：provider 快照内容/顺序完全未改；重复查询同输出
        expect(snapshot.size() == original.size());
        bool same = snapshot.size() == original.size();
        for (size_t i = 0; same && i < snapshot.size(); ++i) {
            same = snapshot[i].m_id == original[i].m_id && snapshot[i].m_status == original[i].m_status;
        }
        expect(same);
        const std::string first = out;
        s.output.contents.clear();
        expect(s.dispatcher->handle("/tasks"));
        expect(s.output.joined() == first);

        // 带参：只提示用法，不调用 provider（不会发取消/变更）。
        s.output.contents.clear();
        expect(s.dispatcher->handle("/tasks now"));
        expect(providerCalls == 3);
        expect(s.output.joined() == std::string("用法：/tasks\n"));
    };
};

int main() {}
