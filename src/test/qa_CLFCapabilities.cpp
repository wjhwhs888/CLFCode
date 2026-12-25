// qa_CLFCapabilities.cpp — 能力层接口契约测试（C1，2026-09-07）
// S1-S8: ICLFFileService 接口契约（CLFFileServiceImpl 进程内实现）
// E1-E5: ToolExecutor 经接口全链路行为保真（write/edit 预览 + TOCTOU + 读失败静默）
//        背景：qa_CLFToolExecutor 原无 Write 工具用例，C1 接口化改写
//        prepareWritePreview 路径后补此覆盖

#include <boost/ut.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

#include "CLFCapabilities/FileOps/CLFDiff.hpp"
#include "CLFCapabilities/FileOps/CLFFileServiceImpl.hpp"
#include "CLFCore/CLFToolExecutor.hpp"
#include "CLFTUI/CLFTerminalEventAdapter.hpp"   // 分册 4：渲染切轨装配
#include "CLFCore/CLFSecurityPolicy.hpp"
#include "CLFTypes/ICLFOutput.hpp"
#include <nlohmann/json.hpp>

using namespace boost::ut;
namespace fs = std::filesystem;

using CLF::CLFCore::CLFToolExecutor;
using CLF::CLFCore::CLFSecurityMode;
using CLF::CLFCore::CLFSecurityPolicy;
using CLF::CLFCore::CLFTool;
using CLF::CLFCore::CLFToolCall;
using CLF::CLFCore::CLFToolRisk;
using CLF::CLFCore::ToolStats;

namespace {

// 在临时目录创建带内容的文件，返回路径；调用方负责删除
std::string makeTempFile(const std::string& name, const std::string& content) {
    fs::path p = fs::temp_directory_path() / name;
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
    f.close();
    return p.string();
}

// ========== S 系列：接口契约接收器与回调 ==========

using CLF::CLFPluginApi::CLFDiffOpCode;
using CLF::CLFPluginApi::CLFFileCallbacks;
using CLF::CLFPluginApi::CLFFileInfo;
using CLF::CLFPluginApi::ICLFFileService;

// 2.1 修正①编译期钉子：ICLFFileService 必须继承 CLFService
// （getService 返回 CLFService* 后 downcast 的类型安全前提）
static_assert(std::is_base_of_v<CLF::CLFPluginApi::CLFService, ICLFFileService>,
              "ICLFFileService must derive from CLFService (2.1 fix #1)");

struct ContentCollector {
    std::string content;
};
struct ErrorCollector {
    std::string error;
};
struct DiffCollector {
    std::vector<CLF::CLFTools::CLFDiffLine> lines;
    CLF::CLFTools::CLFDiffStats stats;
};

void onContent(void* ctx, const char* data, size_t len) {
    static_cast<ContentCollector*>(ctx)->content.append(data, len);
}
void onError(void* ctx, const char* msg) {
    static_cast<ErrorCollector*>(ctx)->error = msg;
}
void onDiffLine(void* ctx, int op, int oldLineNo, int newLineNo, const char* text) {
    auto* c = static_cast<DiffCollector*>(ctx);
    c->lines.push_back({static_cast<CLF::CLFTools::CLFDiffOp>(op), oldLineNo, newLineNo, text});
}
void onStats(void* ctx, int added, int removed, int hunks, int truncated, const char* reason) {
    auto* s = &static_cast<DiffCollector*>(ctx)->stats;
    s->added = added;
    s->removed = removed;
    s->hunks = hunks;
    s->truncated = truncated != 0;
    s->truncReason = reason ? reason : "";
}

// ========== E 系列：MockOutput 与 executor 构造 ==========

class MockOutput : public CLF::CLFTypes::ICLFOutput {
public:
    std::vector<std::string> contents;
    std::vector<std::string> styledLines;

    void emitContent(const std::string& t) override { contents.push_back(t); }
    void emitRaw(const std::string&) override {}
    void emitStyledLine(const std::string& t, LineStyle) override { styledLines.push_back(t); }
    void setStatus(const std::string&, int, int) override {}
    void setStatusTextOnly(const std::string&) override {}
    bool confirm(const std::string&) override { return false; }
    void onInterrupt(std::function<void()>) override {}
    void showProgress(const std::vector<std::string>&) override {}
    void finishProgress(const std::string&) override {}
    void emitError(const std::string&) override {}
    void appendThinking(const std::string&) override {}
    void clearThinking() override {}
    void requestRefresh() override {}

    bool anyStyledContains(const std::string& needle) const {
        for (const auto& s : styledLines)
            if (s.find(needle) != std::string::npos) return true;
        return false;
    }
    bool anyContentContains(const std::string& needle) const {
        for (const auto& s : contents)
            if (s.find(needle) != std::string::npos) return true;
        return false;
    }
};

// Edit 模式（L3：Write 工具走确认流）+ 非渐进（thinkingSec=nullptr）。
// 分册 4 渲染切轨装配：bus(false) + render 适配器；execute 点调用内置
// drainAll——diff 渲染断言（anyStyledContains）经适配器 DiffPreview 重建
struct WriteExecutorHarness {
    CLF::CLFTypes::CLFEventBus bus{false};
    CLF::CLFTUI::CLFTerminalEventAdapter adapter;
    CLFToolExecutor executor;

    WriteExecutorHarness(std::vector<CLF::CLFCore::CLFTool>& tools,
                         MockOutput& out,
                         CLF::CLFCore::ToolStats& stats,
                         std::function<bool(const std::string&)> confirm,
                         CLFSecurityPolicy& policy,
                         std::atomic<bool>& interruptFlag,
                         const CLF::CLFCore::CLFTimerLabels& labels,
                         CLF::CLFCapabilities::CLFFileServiceImpl& fileService)
        : adapter(&bus, &out, &labels, /*renderToOutput=*/true)
        , executor(tools, policy, std::move(confirm), stats, &fileService,
                   &out, &out, &interruptFlag, &labels, nullptr, &bus) {
    }
    std::vector<CLF::CLFCore::CLFToolResult> execute(
        const std::vector<CLF::CLFCore::CLFToolCall>& calls) {
        auto r = executor.execute(calls);
        bus.drainAll();
        return r;
    }
};

WriteExecutorHarness makeWriteExecutor(std::vector<CLF::CLFCore::CLFTool>& tools,
                                       MockOutput& out,
                                       CLF::CLFCore::ToolStats& stats,
                                       std::function<bool(const std::string&)> confirm) {
    static CLF::CLFCore::CLFTimerLabels labels;
    static CLFSecurityPolicy policy(CLFSecurityMode::Edit);  // L3：写/命令需确认
    static std::atomic<bool> interruptFlag{false};
    static CLF::CLFCapabilities::CLFFileServiceImpl fileService;  // 无状态转调层
    return WriteExecutorHarness(tools, out, stats, std::move(confirm), policy,
                                interruptFlag, labels, fileService);
}

CLF::CLFCore::CLFTool makeWriteTool(const std::string& name, int& handlerCalls) {
    CLF::CLFCore::CLFTool t;
    t.m_name = name;
    t.m_risk = CLF::CLFCore::CLFToolRisk::Write;
    t.m_handler = [&handlerCalls](const std::string&) {
        ++handlerCalls;
        return std::string(R"({"success":true})");
    };
    return t;
}

} // anonymous namespace

const boost::ut::suite<"CLFCapabilities"> tests = [] {
    // ========== S1/S2: readFile 契约 ==========

    "S1 readFile 成功：内容整块推 + 元信息"_test = [] {
        auto path = makeTempFile("clf_qa_cap_s1.txt", "hello capability");
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        ContentCollector col;
        CLFFileCallbacks cb;
        cb.onContent = onContent;
        CLFFileInfo info;
        expect(svc.readFile(path.c_str(), &info, &col, &cb));
        expect(col.content == std::string("hello capability"));
        expect(info.size == 16u);
        expect(info.mtime > 0u);
        fs::remove(path);
    };

    "S2 readFile 失败：false + onError + info 置零"_test = [] {
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        ErrorCollector err;
        CLFFileCallbacks cb;
        cb.onError = onError;
        CLFFileInfo info{42, 42};
        expect(!svc.readFile("__clf_no_such_cap_s2__.txt", &info, &err, &cb));
        expect(info.mtime == 0u);
        expect(info.size == 0u);
        expect(err.error.find("Cannot open") != std::string::npos);
    };

    // ========== S3/S4: previewEdit 契约 ==========

    "S3 previewEdit 成功：新内容整块推"_test = [] {
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        ContentCollector col;
        CLFFileCallbacks cb;
        cb.onContent = onContent;
        expect(svc.previewEdit("aXb", 3, "X", "Y", &col, &cb));
        expect(col.content == std::string("aYb"));
    };

    "S4 previewEdit 失败：false + onError"_test = [] {
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        ErrorCollector err;
        CLFFileCallbacks cb;
        cb.onError = onError;
        expect(!svc.previewEdit("abc", 3, "zzz", "y", &err, &cb));
        expect(err.error.find("not found in file") != std::string::npos);
    };

    // ========== S5/S6: computeDiff 契约 ==========

    "S5 computeDiff：统计 + 行流（op 编码正确）"_test = [] {
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        DiffCollector col;
        CLFFileCallbacks cb;
        cb.onDiffLine = onDiffLine;
        cb.onStats = onStats;
        expect(svc.computeDiff("a\nb\n", "a\nc\n", 5, &col, &cb));
        expect(col.stats.added == 1);
        expect(col.stats.removed == 1);
        expect(!col.stats.truncated);
        bool hasRemoveB = false, hasAddC = false;
        for (const auto& l : col.lines) {
            if (l.op == CLF::CLFTools::CLFDiffOp::Remove && l.text == "b") hasRemoveB = true;
            if (l.op == CLF::CLFTools::CLFDiffOp::Add && l.text == "c") hasAddC = true;
        }
        expect(hasRemoveB);
        expect(hasAddC);
    };

    "S5b 行切分根因回归：末尾换行终止上一行，不造幽灵空行（新建2行文件 +2 非+3）"_test = [] {
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        auto diffOf = [&](const std::string& oldText, const std::string& newText) {
            DiffCollector col;
            CLFFileCallbacks cb{};
            cb.onDiffLine = onDiffLine;
            cb.onStats = onStats;
            expect(svc.computeDiff(oldText.c_str(), newText.c_str(), 5, &col, &cb));
            return col;
        };
        // 真实冒烟复现：空文件→"alpha\nbeta\n"（两行）应为 +2，而不是把尾换行算第3个空行。
        DiffCollector two = diffOf("", "alpha\nbeta\n");
        expect(two.stats.added == 2);
        expect(two.stats.removed == 0);
        expect(two.stats.hunks == 1);
        std::vector<std::string> added;
        for (const auto& l : two.lines) if (l.op == CLF::CLFTools::CLFDiffOp::Add) added.push_back(l.text);
        expect(added.size() == 2_ul);
        expect(added.size() == 2_ul && added[0] == std::string("alpha") && added[1] == std::string("beta"));

        // 删除文件反向：同样只有两行被移除。
        DiffCollector removed = diffOf("alpha\nbeta\n", "");
        expect(removed.stats.removed == 2);
        expect(removed.stats.added == 0);

        // 只有换行符的文件是“一行空行”，不是两行。
        DiffCollector justNewline = diffOf("", "\n");
        expect(justNewline.stats.added == 1);
        expect(justNewline.stats.removed == 0);
        bool oneEmptyAdd = justNewline.lines.size() == 1_ul
            && justNewline.lines[0].op == CLF::CLFTools::CLFDiffOp::Add
            && justNewline.lines[0].text.empty();
        expect(oneEmptyAdd);
        DiffCollector justNewlineRemoved = diffOf("\n", "");
        expect(justNewlineRemoved.stats.removed == 1 && justNewlineRemoved.stats.added == 0);

        // 文件中间的空行仍是真实行：a / 空行 / b = 3 行。
        DiffCollector middleBlank = diffOf("", "a\n\nb\n");
        expect(middleBlank.stats.added == 3);
        added.clear();
        for (const auto& l : middleBlank.lines) if (l.op == CLF::CLFTools::CLFDiffOp::Add) added.push_back(l.text);
        expect(added.size() == 3_ul);
        expect(added.size() == 3_ul && added[0] == std::string("a") && added[1].empty() && added[2] == std::string("b"));
        DiffCollector trailingBlank = diffOf("", "a\n\n");
        expect(trailingBlank.stats.added == 2);   // a + 一个空行；尾换行不再多造一个

        // 无尾换行仍是2行；只补尾换行不新增行（0/0），内容行数不变。
        expect(diffOf("", "a\nb").stats.added == 2);
        DiffCollector onlyEolAdded = diffOf("a\nb", "a\nb\n");
        expect(onlyEolAdded.stats.added == 0 && onlyEolAdded.stats.removed == 0 && onlyEolAdded.lines.empty());
        expect(diffOf("", "").lines.empty());
    };

    "S6 computeDiff 超限截断：truncated + 原因"_test = [] {
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        std::string big(600 * 1024, 'x');
        DiffCollector col;
        CLFFileCallbacks cb;
        cb.onDiffLine = onDiffLine;
        cb.onStats = onStats;
        expect(svc.computeDiff(big.c_str(), big.c_str(), 5, &col, &cb));
        expect(col.stats.truncated);
        expect(col.stats.truncReason.find("diff skipped") != std::string::npos);
        expect(col.lines.empty());
    };

    "S6b diff 截断边界：恰好500KB/3000行不截断、超1字节即截断；200已渲染行后仅剩余不渲染行不误标截断"_test = [] {
        using CLF::CLFTools::CLFDiffStats;
        using CLF::CLFTools::computeDiff;
        {
            const std::string exactly = std::string(500 * 1024, 'x');
            CLFDiffStats st;
            (void)computeDiff(exactly, exactly, st);
            expect(!st.truncated);   // 500KB 恰好在允许边界内
            const std::string over = exactly + "y";
            CLFDiffStats st2;
            auto lines = computeDiff(exactly, over, st2);
            expect(st2.truncated);
            expect(st2.truncReason.find("500KB") != std::string::npos);
            expect(lines.empty());
        }
        {
            std::string same3000;
            for (int i = 0; i < 3000; ++i) same3000 += "same-line\n";
            CLFDiffStats st;
            (void)computeDiff(same3000, same3000, st);
            expect(!st.truncated);   // 3000 源行恰好在允许边界内
            const std::string over3000 = same3000 + "one-more-line\n";
            CLFDiffStats st2;
            auto lines = computeDiff(same3000, over3000, st2);
            expect(st2.truncated);
            expect(st2.truncReason.find("3000") != std::string::npos);
            expect(lines.empty());
        }
        {
            // 中段改95行 → raw 变更 190 行 + 前后各5 raw Keep = 恰好200个可渲染行；
            // 后面还有大量不改的行（raw Keep 但 keepFlag=false，不会渲染）。
            std::vector<std::string> oldLines;
            std::vector<std::string> newLines;
            for (int i = 0; i < 1000; ++i) {
                oldLines.push_back("line-" + std::to_string(i));
                newLines.push_back(i >= 100 && i < 195
                    ? "CHANGED-" + std::to_string(i) : oldLines.back());
            }
            auto join = [](const std::vector<std::string>& v) {
                std::string s;
                for (const auto& line : v) s += line + "\n";
                return s;
            };
            CLFDiffStats st;
            const auto lines = computeDiff(join(oldLines), join(newLines), st);
            expect(st.added == 95);
            expect(st.removed == 95);
            expect(st.hunks == 1);
            expect(!st.truncated);   // 恰好200行全部已渲染，无省略内容，不能误报截断
            bool zeroOmitted = false;
            for (const auto& l : lines) {
                if (l.text.find("0 lines omitted") != std::string::npos) zeroOmitted = true;
            }
            expect(!zeroOmitted);

            // 相同中段改96行→可渲染202行，超过200上限2行：必须标截断并明示剩余。
            std::vector<std::string> newLines2 = oldLines;
            for (int i = 100; i < 196; ++i) newLines2[i] = "CHANGED-" + std::to_string(i);
            CLFDiffStats st2;
            const auto lines2 = computeDiff(join(oldLines), join(newLines2), st2);
            expect(st2.added == 96 && st2.removed == 96 && st2.hunks == 1);
            expect(st2.truncated);
            bool hasOmittedMarker = false;
            for (const auto& l : lines2) {
                if (l.text.find("2 lines omitted") != std::string::npos) hasOmittedMarker = true;
            }
            expect(hasOmittedMarker);
        }
    };

    // ========== S7/S8: getFileInfo 与空回调防御 ==========

    "S7 getFileInfo：存在/不存在"_test = [] {
        auto path = makeTempFile("clf_qa_cap_s7.txt", "xyz");
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        auto info = svc.getFileInfo(path.c_str());
        expect(info.size == 3u);
        expect(info.mtime > 0u);
        auto bad = svc.getFileInfo("__clf_no_such_cap_s7__.txt");
        expect(bad.mtime == 0u);
        expect(bad.size == 0u);
        fs::remove(path);
    };

    "S8 空回调防御：cb=nullptr / 回调全 null / info=nullptr 不崩"_test = [] {
        auto path = makeTempFile("clf_qa_cap_s8.txt", "def");
        CLF::CLFCapabilities::CLFFileServiceImpl svc;
        CLFFileCallbacks emptyCb;  // 全 null 函数指针
        CLFFileInfo info;
        ContentCollector col;

        expect(svc.readFile(path.c_str(), &info, &col, nullptr));       // cb=nullptr
        expect(svc.readFile(path.c_str(), nullptr, &col, &emptyCb));    // info=nullptr
        expect(!svc.readFile("__clf_no_such_cap_s8__.txt", &info, &col, nullptr));
        expect(svc.previewEdit("a", 1, "a", "b", &col, nullptr));
        expect(svc.computeDiff("a", "b", 5, nullptr, nullptr));         // ctx/cb 全 null
        fs::remove(path);
    };

    // ========== E1: write_file 预览全链路（经接口） ==========

    "E1 write_file：预览 diff 渲染 + 确认 + handler 执行"_test = [] {
        auto path = makeTempFile("clf_qa_cap_e1.txt", "line1\nline2\n");
        std::vector<CLF::CLFCore::CLFTool> tools;
        int handlerCalls = 0;
        tools.push_back(makeWriteTool("write_file", handlerCalls));

        MockOutput out;
        CLF::CLFCore::ToolStats stats;
        std::string confirmPrompt;
        auto executor = makeWriteExecutor(tools, out, stats,
            [&](const std::string& p) { confirmPrompt = p; return true; });

        CLF::CLFCore::CLFToolCall call;
        call.m_name = "write_file";
        // 经 json 对象构造：Windows 路径反斜杠须转义（手拼会成非法 JSON 转义）
        nlohmann::json args;
        args["path"] = path;
        args["content"] = "line1\nlineX\n";
        call.m_arguments = args.dump();
        auto results = executor.execute({call});

        expect(results.size() == 1u);
        expect(handlerCalls == 1);
        expect(confirmPrompt.find(path) != std::string::npos);
        expect(out.anyStyledContains("+1 -1"));        // 摘要行
        expect(out.anyStyledContains("+ lineX"));      // 加行（行号列后）
        expect(out.anyStyledContains("- line2"));      // 删行
        fs::remove(path);
    };

    // ========== E2: edit_file 预览成功 ==========

    "E2 edit_file：previewEdit 成功 → diff + handler 执行"_test = [] {
        auto path = makeTempFile("clf_qa_cap_e2.txt", "aaa\nbbb\n");
        std::vector<CLF::CLFCore::CLFTool> tools;
        int handlerCalls = 0;
        tools.push_back(makeWriteTool("edit_file", handlerCalls));

        MockOutput out;
        CLF::CLFCore::ToolStats stats;
        auto executor = makeWriteExecutor(tools, out, stats,
            [](const std::string&) { return true; });

        CLF::CLFCore::CLFToolCall call;
        call.m_name = "edit_file";
        nlohmann::json args;
        args["path"] = path;
        args["old_string"] = "bbb";
        args["new_string"] = "BBB";
        call.m_arguments = args.dump();
        auto results = executor.execute({call});

        expect(results.size() == 1u);
        expect(handlerCalls == 1);
        expect(out.anyStyledContains("+ BBB"));
        expect(out.anyStyledContains("- bbb"));
        fs::remove(path);
    };

    // ========== E3: edit_file 预览失败（行为保真：错误回传 + handler 不调） ==========

    "E3 edit_file：previewEdit 失败 → 错误回传 + handler 不执行"_test = [] {
        auto path = makeTempFile("clf_qa_cap_e3.txt", "aaa\n");
        std::vector<CLF::CLFCore::CLFTool> tools;
        int handlerCalls = 0;
        tools.push_back(makeWriteTool("edit_file", handlerCalls));

        MockOutput out;
        CLF::CLFCore::ToolStats stats;
        auto executor = makeWriteExecutor(tools, out, stats,
            [](const std::string&) { return true; });

        CLF::CLFCore::CLFToolCall call;
        call.m_name = "edit_file";
        nlohmann::json args;
        args["path"] = path;
        args["old_string"] = "zzz";
        args["new_string"] = "y";
        call.m_arguments = args.dump();
        auto results = executor.execute({call});

        expect(results.size() == 1u);
        expect(handlerCalls == 0);
        expect(results[0].m_content.find("not found in file") != std::string::npos);
        expect(out.anyContentContains("✗"));
        fs::remove(path);
    };

    // ========== E4: TOCTOU（经接口 getFileInfo；确认后文件被改 → 阻断） ==========

    "E4 TOCTOU：确认期间文件被改 → 阻断 + handler 不执行"_test = [] {
        auto path = makeTempFile("clf_qa_cap_e4.txt", "v1");
        std::vector<CLF::CLFCore::CLFTool> tools;
        int handlerCalls = 0;
        tools.push_back(makeWriteTool("write_file", handlerCalls));

        MockOutput out;
        CLF::CLFCore::ToolStats stats;
        // 确认回调内改写文件（size 变化）→ Step 5 TOCTOU 检测
        auto executor = makeWriteExecutor(tools, out, stats,
            [&](const std::string&) {
                std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
                f << "v1-CHANGED-LONGER";
                f.close();
                return true;
            });

        CLF::CLFCore::CLFToolCall call;
        call.m_name = "write_file";
        nlohmann::json args;
        args["path"] = path;
        args["content"] = "new";
        call.m_arguments = args.dump();
        auto results = executor.execute({call});

        expect(results.size() == 1u);
        expect(handlerCalls == 0);
        expect(results[0].m_content.find("File modified after preview") != std::string::npos);
        fs::remove(path);
    };

    // ========== E5: 读失败静默保真（不存在路径 = 新文件语义） ==========

    "E5 write_file 不存在路径：读失败静默 → 全 Add + handler 执行"_test = [] {
        std::vector<CLF::CLFCore::CLFTool> tools;
        int handlerCalls = 0;
        tools.push_back(makeWriteTool("write_file", handlerCalls));

        MockOutput out;
        CLF::CLFCore::ToolStats stats;
        auto executor = makeWriteExecutor(tools, out, stats,
            [](const std::string&) { return true; });

        CLF::CLFCore::CLFToolCall call;
        call.m_name = "write_file";
        call.m_arguments = R"({"path":"__clf_no_such_cap_e5__.txt","content":"brand new"})";
        auto results = executor.execute({call});

        expect(results.size() == 1u);
        expect(handlerCalls == 1);       // 未被读失败阻断（新文件语义）
        expect(out.anyStyledContains("+ brand new"));
    };
};

int main() {}
