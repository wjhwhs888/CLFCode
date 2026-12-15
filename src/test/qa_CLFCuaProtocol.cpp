// qa_CLFCuaProtocol.cpp — CUA C-low 切片：帧/JSON 白名单/hello/预算（PT 子集）

#include <boost/ut.hpp>
#include <string>
#include <vector>

#include "CLFComputerUse/CLFCuaProtocol.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;

namespace {

std::vector<std::uint8_t> rawFrame(const std::string& text) {
    std::vector<std::uint8_t> out;
    const auto n = static_cast<std::uint32_t>(text.size());
    out.push_back(static_cast<std::uint8_t>(n & 0xFF));
    out.push_back(static_cast<std::uint8_t>((n >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((n >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((n >> 24) & 0xFF));
    out.insert(out.end(), text.begin(), text.end());
    return out;
}

std::string asString(const std::vector<std::uint8_t>& bytes) {
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

nlohmann::json validHello() {
    return nlohmann::json{
        {"protocolVersion", kProtocolVersion},
        {"helperVersion", "0.1.0"},
        {"platform", "windows"},
        {"input_routes", nlohmann::json::array({"window_messages"})},
        {"methods", nlohmann::json::array({"hello", "list_windows", "screenshot",
                                            "click", "scroll", "type_text",
                                            "press_key", "shutdown", "cancel"})},
        {"coordinate_space", "screenshot_pixels"},
        {"session_locked", false},
    };
}

} // namespace

suite qa_CLFCuaProtocol = [] {
    "PT-01 request/response/hello/cancel/shutdown 编码往返；中文 UTF-8；id 不丢精度"_test = [] {
        const std::uint64_t bigId = 0x123456789ABCDEF0ull;
        std::vector<std::uint8_t> frame;
        std::string err;
        expect(encodeRequest(bigId, CLFCuaMethod::TypeText,
                             nlohmann::json{{"window_id", "0x1A2B"}, {"text", "你好，世界"}},
                             frame, err));
        const CLFDecodeResult req = decodeFrame(asString(frame));
        expect(req.m_status == CLFDecodeStatus::Ok);
        expect(req.m_frame.m_id == bigId);
        expect(!req.m_frame.m_isResponse);
        expect(req.m_frame.m_method == CLFCuaMethod::TypeText);
        expect(req.m_frame.m_params["text"] == "你好，世界");
        expect(req.m_frame.m_params["window_id"] == "0x1A2B");

        expect(encodeResponseOk(bigId, nlohmann::json{{"status", "captured"}}, frame, err));
        const auto resp = decodeFrame(asString(frame));
        expect(resp.m_status == CLFDecodeStatus::Ok);
        expect(resp.m_frame.m_isResponse && resp.m_frame.m_ok);
        expect(resp.m_frame.m_result["status"] == "captured");

        expect(encodeResponseError(bigId, CLFCuaError{"CUA_INPUT_UNSUPPORTED", "unsupported", false, false, 7},
                                   frame, err));
        const auto bad = decodeFrame(asString(frame));
        expect(bad.m_status == CLFDecodeStatus::Ok);
        expect(bad.m_frame.m_isResponse && !bad.m_frame.m_ok);
        expect(bad.m_frame.m_error.m_code == "CUA_INPUT_UNSUPPORTED");
        expect(bad.m_frame.m_error.m_sentUtf16Units == 7);

        expect(encodeRequest(9, CLFCuaMethod::Cancel, nlohmann::json{{"target_id", bigId}}, frame, err));
        const auto cancel = decodeFrame(asString(frame));
        expect(cancel.m_status == CLFDecodeStatus::Ok);
        expect(cancel.m_frame.m_id == 9u);
        expect(cancel.m_frame.m_method == CLFCuaMethod::Cancel);
        expect(cancel.m_frame.m_params["target_id"].get<std::uint64_t>() == bigId);
        expect(encodeRequest(10, CLFCuaMethod::Shutdown, nlohmann::json::object(), frame, err));
        expect(decodeFrame(asString(frame)).m_frame.m_method == CLFCuaMethod::Shutdown);
        expect(std::string(methodName(CLFCuaMethod::Hello)) == std::string("hello"));
        expect(parseMethod("press_key").has_value());
        expect(!parseMethod("launch").has_value());
    };

    "PT-02 空/半帧 NeedMore；零长度/超长/坏 JSON 拒绝，不按声明长度无界分配"_test = [] {
        expect(decodeFrame("").m_status == CLFDecodeStatus::NeedMore);
        expect(decodeFrame(std::string("\x02\x00", 2)).m_status == CLFDecodeStatus::NeedMore);
        const auto half = rawFrame("{\"id\":1}");
        expect(decodeFrame(std::string_view(reinterpret_cast<const char*>(half.data()), 6)).m_status ==
               CLFDecodeStatus::NeedMore);
        expect(decodeFrame(asString(rawFrame(""))).m_status == CLFDecodeStatus::Error);
        const auto over = rawFrame("{}");
        std::vector<std::uint8_t> oversized(4 + 0, 0);
        const std::uint32_t tooBig = static_cast<std::uint32_t>(kMaxResponseBytes + 1);
        oversized[0] = static_cast<std::uint8_t>(tooBig & 0xFF);
        oversized[1] = static_cast<std::uint8_t>((tooBig >> 8) & 0xFF);
        oversized[2] = static_cast<std::uint8_t>((tooBig >> 16) & 0xFF);
        oversized[3] = static_cast<std::uint8_t>((tooBig >> 24) & 0xFF);
        const auto r = decodeFrame(asString(oversized));
        expect(r.m_status == CLFDecodeStatus::Error);
        expect(r.m_error.find("limit") != std::string::npos);
        (void)over;
        expect(decodeFrame(asString(rawFrame("{bad"))).m_status == CLFDecodeStatus::Error);
    };

    "PT-03 坏 UTF-8/JSON、缺字段、类型错、多余字段 → 协议错"_test = [] {
        auto d = [](const std::string& json) { return decodeFrame(asString(rawFrame(json))).m_status; };
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"hello\",\"params\":{}}") ==
               CLFDecodeStatus::Ok);
        expect(d("{\"kind\":\"request\",\"method\":\"hello\",\"params\":{}}") == CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"hello\"}") == CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"hello\",\"params\":[],\"extra\":1}") ==
               CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"bogus\"}") == CLFDecodeStatus::Error);
        expect(d("{\"id\":\"1\",\"kind\":\"request\",\"method\":\"hello\",\"params\":{}}") ==
               CLFDecodeStatus::Error);
        std::string invalidUtf8 = "{\"id\":1,\"kind\":\"request\",\"method\":\"hello\",\"params\":{\"x\":\"";
        invalidUtf8.push_back(static_cast<char>(0xFF));
        invalidUtf8 += "\"}}";
        expect(decodeFrame(asString(rawFrame(invalidUtf8))).m_status == CLFDecodeStatus::Error);
        expect(decodeFrame(asString(rawFrame("[]"))).m_status == CLFDecodeStatus::Error);
    };

    "PT-04 未知 method/危险路径/参数缺漏或越界/非法错误对象 → 白名单拒绝"_test = [] {
        auto d = [](const std::string& json) { return decodeFrame(asString(rawFrame(json))); };
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"eval\",\"params\":{}}").m_status ==
               CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"launch\",\"params\":{\"path\":\"x\"}}").m_status ==
               CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"cancel\",\"params\":{}}").m_status ==
               CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"request\",\"method\":\"cancel\",\"params\":{\"target_id\":1,\"x\":2}}").m_status ==
               CLFDecodeStatus::Error);
        expect(d("{\"id\":1,\"kind\":\"response\",\"ok\":false,\"error\":{\"code\":\"X\",\"message\":\"m\",\"dispatched\":false,\"uncertain\":false,\"body\":\"secret\"}}").m_status ==
               CLFDecodeStatus::Error);
        std::string err;
        std::vector<std::uint8_t> out;
        expect(!encodeRequest(1, CLFCuaMethod::Click, nlohmann::json::array(), out, err));
        expect(!encodeResponseError(1, CLFCuaError{"", "x", false, false, -1}, out, err));
        expect(!encodeResponseError(1, CLFCuaError{"X", "x", false, false, -1}, out, err));
    };

    "PT-06 cancel 用独立 id/target_id；PT-07 hello 严格校验（谎报/缺项/多项拒绝）"_test = [] {
        CLFCuaError err;
        std::string message;
        expect(validateHelloResult(validHello(), message));
        auto badPlatform = validHello(); badPlatform["platform"] = "linux";
        expect(!validateHelloResult(badPlatform, message));
        auto badVersion = validHello(); badVersion["protocolVersion"] = 2;
        expect(!validateHelloResult(badVersion, message));
        auto badRoutes = validHello(); badRoutes["input_routes"] = nlohmann::json::array({"window_messages", "system"});
        expect(!validateHelloResult(badRoutes, message));
        auto badCoord = validHello(); badCoord["coordinate_space"] = "screen";
        expect(!validateHelloResult(badCoord, message));
        auto missing = validHello(); missing.erase("session_locked");
        expect(!validateHelloResult(missing, message));
        auto extra = validHello(); extra["methods"].push_back("launch");
        expect(!validateHelloResult(extra, message));
        auto duplicate = validHello(); duplicate["methods"].push_back("hello");
        expect(!validateHelloResult(duplicate, message));
        (void)err;
    };

    "预算纯函数：Te250/R1500/transport500/grace2000；单击/双击/单键/type_text/hello/screenshot"_test = [] {
        expect(kProtocolVersion == 1u);
        expect(kMaxRequestBytes == 64u * 1024);
        expect(kMaxResponseBytes == 256u * 1024);
        expect(clickPlannedEvents(true, 1) == 2);
        expect(clickPlannedEvents(true, 2) == 4);
        expect(clickPlannedEvents(false, 1) == 2);
        expect(scrollPlannedEvents() == 1);
        expect(pressKeyPlannedEvents() == 2);
        expect(typeTextPlannedEvents(2048) == 2048);
        expect(typeTextPlannedEvents(3000) == 2048);   // 上限夹紧，参数层另行拒绝
        expect(helperBudgetMs(2) == 2000);
        expect(helperBudgetMs(4) == 2500);
        expect(helperBudgetMs(2048) == 513500);
        expect(parentWaitMs(2) == 2500);
        expect(parentWaitMs(4) == 3000);
        expect(cancelGraceMs() == 2000);
        expect(kHelloTimeoutMs == 3000);
        expect(kScreenshotTimeoutMs == 5000);
    };
};

int main() {}
