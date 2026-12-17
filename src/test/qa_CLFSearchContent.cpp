// qa_CLFSearchContent.cpp — search_content head/tail 环形截断测试（T2'）
// P0-2: 停表式截断 → head 240 + tail 240 环形缓冲（总预算 500 不变）

#include <boost/ut.hpp>
#include "CLFTestTempDir.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CLFTools/CLFSearchContent.hpp"

using namespace boost::ut;
using CLF::CLFTools::searchContent;
using CLF::CLFTools::CLFSearchResultStats;

namespace {

// 写入含 N 行 "needle line i" 的文件，返回行列表
void writeNeedleFile(const std::filesystem::path& file, int n) {
    std::ofstream f(file);
    for (int i = 0; i < n; ++i)
        f << "needle line " << i << "\n";
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) {
            lines.push_back(text.substr(pos));
            break;
        }
        lines.push_back(text.substr(pos, nl - pos));
        pos = nl + 1;
    }
    if (!lines.empty() && lines.back().empty()) lines.pop_back();  // 尾部换行
    return lines;
}

} // anonymous namespace

const boost::ut::suite<"CLFSearchContent"> tests = [] {
    "恰好 500 结果：head 240 + 省略 20 + tail 240 + 截断标记"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_search_test_");
        writeNeedleFile(dir.path() / "f.txt", 500);

        CLFSearchResultStats capped;
        auto out = searchContent("needle", dir.path().string(), "", {}, &capped);
        auto lines = splitLines(out);

        // Round65：500触顶后端stats必须标truncated/不完整；500/1只是已找到下界，不当完整全集。
        expect(capped.m_valid && capped.m_truncated && !capped.m_interrupted);
        expect(capped.m_matchedLineCount == 500 && capped.m_matchedFileCount == 1);
        expect(!capped.m_countsComplete);
        expect(lines.size() == 482);  // 240 + 1 省略 + 240 + 1 截断标记
        expect(lines[0] == "f.txt:1: needle line 0");
        expect(lines[239] == "f.txt:240: needle line 239");
        expect(lines[240] == "[中间省略 20 行]");
        expect(lines[241] == "f.txt:261: needle line 260");
        expect(lines[480] == "f.txt:500: needle line 499");
        expect(lines[481].find("[结果超过 500 行，已截断]") != std::string::npos);
    };

    "300 结果（<480）：无省略标记，顺序完整"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_search_test_");
        writeNeedleFile(dir.path() / "f.txt", 300);

        CLFSearchResultStats middle;
        auto out = searchContent("needle", dir.path().string(), "", {}, &middle);
        auto lines = splitLines(out);

        // 300<500且无中断/跳过大文件：即使head/tail中间省略，后端权威计数仍完整精确。
        expect(middle.m_valid && middle.m_matchedLineCount == 300 && middle.m_matchedFileCount == 1);
        expect(middle.m_countsComplete && !middle.m_truncated && !middle.m_interrupted);
        expect(lines.size() == 300);
        expect(lines[0] == "f.txt:1: needle line 0");
        expect(lines[299] == "f.txt:300: needle line 299");
        for (const auto& l : lines)
            expect(l.find("省略") == std::string::npos);
    };

    "无匹配：'(no matches)'"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_search_test_");
        writeNeedleFile(dir.path() / "f.txt", 5);

        auto out = searchContent("zzz-no-such", dir.path().string(), "");
        expect(out == "(no matches)");
    };

    "后端权威统计：跨文件去重命中行/文件；完整精确、500触顶/中断只作下界；零命中完整0；校验失败invalid"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_search_stats_");
        writeNeedleFile(dir.path() / "a.txt", 2);
        writeNeedleFile(dir.path() / "b.txt", 3);
        std::filesystem::create_directory(dir.path() / "sub");
        writeNeedleFile(dir.path() / "sub" / "c.txt", 4);
        {
            CLFSearchResultStats s;
            auto out = searchContent("needle", dir.path().string(), "", {}, &s);
            expect(out.find("[结果超过") == std::string::npos);
            expect(s.m_valid);
            expect(s.m_matchedLineCount == 9);   // 2+3+4
            expect(s.m_matchedFileCount == 3);   // a,b,sub/c 去重
            expect(s.m_countsComplete);
            expect(!s.m_truncated && !s.m_interrupted);
        }
        {
            CLFSearchResultStats s;
            (void)searchContent("zzz-no-such", dir.path().string(), "", {}, &s);
            expect(s.m_valid);
            expect(s.m_matchedLineCount == 0);
            expect(s.m_matchedFileCount == 0);
            expect(s.m_countsComplete);          // 合法零命中=完整0
            expect(!s.m_truncated && !s.m_interrupted);
        }
        {
            CLFSearchResultStats s;
            (void)searchContent("needle", dir.path().string(), ".txt", {}, &s);
            expect(s.m_matchedLineCount == 9 && s.m_matchedFileCount == 3);   // 全部txt含sub
        }
        {
            // 回调立即取消：valid但countsComplete=false/ interrupted，决不当完整0。
            CLFSearchResultStats s;
            (void)searchContent("needle", dir.path().string(), "", [] { return true; }, &s);
            expect(s.m_valid && s.m_interrupted);
            expect(!s.m_countsComplete && !s.m_truncated);
            expect(s.m_matchedLineCount == 0);   // 已找到下界0，不是全集真0
        }
        {
            CLFSearchResultStats s;
            (void)searchContent("", dir.path().string(), "", {}, &s);
            expect(!s.m_valid && !s.m_countsComplete);
        }
    };

    "后端统计完整性：跳过超大文件时即使有小文件命中，countsComplete=false只作下界"_test = [] {
        CLFTest::CLFTestTempDir dir("clf_search_skiplarge_");
        writeNeedleFile(dir.path() / "small.txt", 2);
        {
            std::ofstream big(dir.path() / "big.txt", std::ios::binary);
            std::string chunk(1024 * 1024 + 1, 'x');
            big << chunk;   // >1MB阈值→skippedLarge，不参与扫描
        }
        CLFSearchResultStats s;
        const auto out = searchContent("needle", dir.path().string(), "", {}, &s);
        expect(out.find("跳过 1 个大文件") != std::string::npos);
        expect(s.m_valid && !s.m_interrupted && !s.m_truncated);
        expect(s.m_matchedLineCount == 2 && s.m_matchedFileCount == 1);   // 已找到下界
        expect(!s.m_countsComplete);   // 大文件未扫描，不能当全量命中/完整文件数
    };
};

int main() {}
