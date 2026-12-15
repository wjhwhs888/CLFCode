// CLFCuaProtocol.hpp — CUA helper ↔ 宿主 帧/JSON 协议（设计 §6.2；C-low）

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "CLFComputerUse/CLFCuaTypes.hpp"

namespace CLF::CLFCua {

struct CLFCuaError {
    std::string m_code;                    // 稳定错误码（如 CUA_INPUT_UNSUPPORTED）
    std::string m_message;                 // 安全摘要；不得回显输入正文
    bool m_dispatched = false;
    bool m_uncertain = false;
    std::optional<int> m_sentUtf16Units;
};

struct CLFCuaFrame {
    std::uint64_t m_id = 0;
    bool m_isResponse = false;
    // request
    CLFCuaMethod m_method = CLFCuaMethod::Hello;
    nlohmann::json m_params = nlohmann::json::object();
    // response
    bool m_ok = true;
    nlohmann::json m_result = nlohmann::json::object();
    CLFCuaError m_error;
};

enum class CLFDecodeStatus { Ok, NeedMore, Error };

struct CLFDecodeResult {
    CLFDecodeStatus m_status = CLFDecodeStatus::NeedMore;
    CLFCuaFrame m_frame;
    std::string m_error;
    std::size_t m_consumed = 0;
};

const char* methodName(CLFCuaMethod method);
std::optional<CLFCuaMethod> parseMethod(std::string_view name);

// 帧 = 4 字节小端长度 + UTF-8 JSON；encode 侧做白名单与字段形状检查。
bool encodeRequest(std::uint64_t id, CLFCuaMethod method,
                   const nlohmann::json& params,
                   std::vector<std::uint8_t>& out, std::string& error);
bool encodeResponseOk(std::uint64_t id, const nlohmann::json& result,
                      std::vector<std::uint8_t>& out, std::string& error);
bool encodeResponseError(std::uint64_t id, const CLFCuaError& cuaError,
                         std::vector<std::uint8_t>& out, std::string& error);

// 流式解码：半帧返回 NeedMore（不按声明长度预分配）；Ok 表示消费了一帧，
// m_consumed = 4 + length（调用方可从剩余字节继续解下一帧）。
CLFDecodeResult decodeFrame(std::string_view bytes);

// hello 响应的严格校验（§6.2/§6.5）：任何谎报/缺项/多项都拒绝，不降级。
bool validateHelloResult(const nlohmann::json& result, std::string& error);

} // namespace CLF::CLFCua
