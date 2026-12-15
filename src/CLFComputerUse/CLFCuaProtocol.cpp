// CLFCuaProtocol.cpp — CUA 帧/JSON 协议实现（设计 §6.2；C-low 切片）

#include "CLFComputerUse/CLFCuaProtocol.hpp"

#include <algorithm>
#include <set>
#include <string>

namespace CLF::CLFCua {

namespace {

bool onlyKeys(const nlohmann::json& obj, std::initializer_list<const char*> allowed) {
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        bool found = false;
        for (const char* key : allowed) {
            if (it.key() == key) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}

bool readId(const nlohmann::json& obj, std::uint64_t& out) {
    auto it = obj.find("id");
    if (it == obj.end()) return false;
    if (it->is_number_unsigned()) { out = it->get<std::uint64_t>(); return true; }
    if (it->is_number_integer()) {
        const auto value = it->get<long long>();
        if (value < 0) return false;
        out = static_cast<std::uint64_t>(value);
        return true;
    }
    return false;
}

std::vector<std::uint8_t> makeFrame(const nlohmann::json& body, std::string& error) {
    const std::string text = body.dump(-1, ' ', false,
                                       nlohmann::json::error_handler_t::replace);
    if (text.size() > kMaxResponseBytes) {
        error = "protocol: frame exceeds hard limit";
        return {};
    }
    std::vector<std::uint8_t> out;
    out.reserve(4 + text.size());
    const auto length = static_cast<std::uint32_t>(text.size());
    out.push_back(static_cast<std::uint8_t>(length & 0xFF));
    out.push_back(static_cast<std::uint8_t>((length >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((length >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((length >> 24) & 0xFF));
    out.insert(out.end(), text.begin(), text.end());
    return out;
}

CLFDecodeResult protocolError(std::string message) {
    CLFDecodeResult r;
    r.m_status = CLFDecodeStatus::Error;
    r.m_error = std::move(message);
    return r;
}

} // namespace

const char* methodName(CLFCuaMethod method) {
    switch (method) {
    case CLFCuaMethod::Hello: return "hello";
    case CLFCuaMethod::ListWindows: return "list_windows";
    case CLFCuaMethod::Screenshot: return "screenshot";
    case CLFCuaMethod::Click: return "click";
    case CLFCuaMethod::Scroll: return "scroll";
    case CLFCuaMethod::TypeText: return "type_text";
    case CLFCuaMethod::PressKey: return "press_key";
    case CLFCuaMethod::Shutdown: return "shutdown";
    case CLFCuaMethod::Cancel: return "cancel";
    }
    return "";
}

std::optional<CLFCuaMethod> parseMethod(std::string_view name) {
    for (auto method : {CLFCuaMethod::Hello, CLFCuaMethod::ListWindows,
                        CLFCuaMethod::Screenshot, CLFCuaMethod::Click,
                        CLFCuaMethod::Scroll, CLFCuaMethod::TypeText,
                        CLFCuaMethod::PressKey, CLFCuaMethod::Shutdown,
                        CLFCuaMethod::Cancel}) {
        if (name == methodName(method)) return method;
    }
    return std::nullopt;
}

bool encodeRequest(std::uint64_t id, CLFCuaMethod method,
                   const nlohmann::json& params,
                   std::vector<std::uint8_t>& out, std::string& error) {
    error.clear();
    if (!params.is_object()) { error = "protocol: params must be object"; return false; }
    if (method == CLFCuaMethod::Cancel) {
        if (!onlyKeys(params, {"target_id"}) || !params.contains("target_id")) {
            error = "protocol: cancel requires only target_id";
            return false;
        }
        std::uint64_t target = 0;
        const auto& value = params["target_id"];
        if (value.is_number_unsigned()) target = value.get<std::uint64_t>();
        else if (value.is_number_integer() && value.get<long long>() >= 0)
            target = static_cast<std::uint64_t>(value.get<long long>());
        else { error = "protocol: target_id must be uint64"; return false; }
        (void)target;
    }
    nlohmann::json body{{"id", id}, {"kind", "request"},
                        {"method", methodName(method)}, {"params", params}};
    std::string dumpError;
    out = makeFrame(body, dumpError);
    if (out.empty()) { error = dumpError; return false; }
    if (out.size() - 4 > kMaxRequestBytes) {
        out.clear();
        error = "protocol: request exceeds 64 KiB";
        return false;
    }
    return true;
}

bool encodeResponseOk(std::uint64_t id, const nlohmann::json& result,
                      std::vector<std::uint8_t>& out, std::string& error) {
    error.clear();
    if (!result.is_object()) { error = "protocol: result must be object"; return false; }
    nlohmann::json body{{"id", id}, {"kind", "response"},
                        {"ok", true}, {"result", result}};
    std::string dumpError;
    out = makeFrame(body, dumpError);
    if (out.empty()) { error = dumpError; return false; }
    if (out.size() - 4 > kMaxResponseBytes) {
        out.clear();
        error = "protocol: response exceeds 256 KiB";
        return false;
    }
    return true;
}

bool encodeResponseError(std::uint64_t id, const CLFCuaError& cuaError,
                         std::vector<std::uint8_t>& out, std::string& error) {
    error.clear();
    if (cuaError.m_code.empty()) { error = "protocol: error code required"; return false; }
    nlohmann::json err{{"code", cuaError.m_code}, {"message", cuaError.m_message},
                       {"dispatched", cuaError.m_dispatched},
                       {"uncertain", cuaError.m_uncertain}};
    if (cuaError.m_sentUtf16Units) {
        if (*cuaError.m_sentUtf16Units < 0) {
            error = "protocol: sent_utf16_units must be >= 0";
            return false;
        }
        err["sent_utf16_units"] = *cuaError.m_sentUtf16Units;
    }
    nlohmann::json body{{"id", id}, {"kind", "response"},
                        {"ok", false}, {"error", std::move(err)}};
    std::string dumpError;
    out = makeFrame(body, dumpError);
    if (out.empty()) { error = dumpError; return false; }
    if (out.size() - 4 > kMaxResponseBytes) {
        out.clear();
        error = "protocol: response exceeds 256 KiB";
        return false;
    }
    return true;
}

CLFDecodeResult decodeFrame(std::string_view bytes) {
    if (bytes.size() < 4) return {};   // NeedMore
    const auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
    const std::uint32_t length = static_cast<std::uint32_t>(p[0]) |
                                 (static_cast<std::uint32_t>(p[1]) << 8) |
                                 (static_cast<std::uint32_t>(p[2]) << 16) |
                                 (static_cast<std::uint32_t>(p[3]) << 24);
    if (length == 0) return protocolError("protocol: zero-length frame");
    if (length > kMaxResponseBytes) return protocolError("protocol: declared length exceeds limit");
    if (bytes.size() < 4 + static_cast<std::size_t>(length)) return {};   // NeedMore 半帧
    const std::string_view payload = bytes.substr(4, length);
    nlohmann::json obj;
    try {
        obj = nlohmann::json::parse(payload.begin(), payload.end());
    } catch (const nlohmann::json::exception&) {
        return protocolError("protocol: invalid JSON or UTF-8");
    }
    if (!obj.is_object()) return protocolError("protocol: frame must be object");
    CLFDecodeResult result;
    std::uint64_t id = 0;
    if (!readId(obj, id)) return protocolError("protocol: missing/invalid id");
    if (!obj.contains("kind") || !obj["kind"].is_string())
        return protocolError("protocol: missing/invalid kind");
    const std::string kind = obj["kind"].get<std::string>();
    result.m_frame.m_id = id;
    if (kind == "request") {
        if (length > kMaxRequestBytes) return protocolError("protocol: request exceeds 64 KiB");
        if (!onlyKeys(obj, {"id", "kind", "method", "params"}) ||
            !obj.contains("method") || !obj["method"].is_string() ||
            !obj.contains("params") || !obj["params"].is_object()) {
            return protocolError("protocol: invalid request fields");
        }
        const auto parsed = parseMethod(obj["method"].get<std::string>());
        if (!parsed) return protocolError("protocol: method not in whitelist");
        result.m_frame.m_isResponse = false;
        result.m_frame.m_method = *parsed;
        result.m_frame.m_params = obj["params"];
        if (*parsed == CLFCuaMethod::Cancel) {
            if (!onlyKeys(obj["params"], {"target_id"}) ||
                !obj["params"].contains("target_id") ||
                !(obj["params"]["target_id"].is_number_unsigned() ||
                  (obj["params"]["target_id"].is_number_integer() &&
                   obj["params"]["target_id"].get<long long>() >= 0))) {
                return protocolError("protocol: invalid cancel params");
            }
        }
    } else if (kind == "response") {
        if (!obj.contains("ok") || !obj["ok"].is_boolean())
            return protocolError("protocol: missing/invalid ok");
        result.m_frame.m_isResponse = true;
        result.m_frame.m_ok = obj["ok"].get<bool>();
        if (result.m_frame.m_ok) {
            if (!onlyKeys(obj, {"id", "kind", "ok", "result"}) ||
                !obj.contains("result") || !obj["result"].is_object()) {
                return protocolError("protocol: invalid success response fields");
            }
            result.m_frame.m_result = obj["result"];
        } else {
            if (!onlyKeys(obj, {"id", "kind", "ok", "error"}) ||
                !obj.contains("error") || !obj["error"].is_object()) {
                return protocolError("protocol: invalid error response fields");
            }
            const auto& err = obj["error"];
            if (!onlyKeys(err, {"code", "message", "dispatched", "uncertain",
                                "sent_utf16_units"}) ||
                !err.contains("code") || !err["code"].is_string() ||
                !err.contains("message") || !err["message"].is_string() ||
                !err.contains("dispatched") || !err["dispatched"].is_boolean() ||
                !err.contains("uncertain") || !err["uncertain"].is_boolean()) {
                return protocolError("protocol: invalid error object");
            }
            CLFCuaError e;
            e.m_code = err["code"].get<std::string>();
            e.m_message = err["message"].get<std::string>();
            e.m_dispatched = err["dispatched"].get<bool>();
            e.m_uncertain = err["uncertain"].get<bool>();
            if (e.m_code.empty()) return protocolError("protocol: empty error code");
            if (err.contains("sent_utf16_units")) {
                if (!err["sent_utf16_units"].is_number_unsigned())
                    return protocolError("protocol: invalid sent_utf16_units");
                e.m_sentUtf16Units = err["sent_utf16_units"].get<int>();
            }
            result.m_frame.m_error = std::move(e);
        }
    } else {
        return protocolError("protocol: unknown kind");
    }
    result.m_status = CLFDecodeStatus::Ok;
    result.m_consumed = 4 + static_cast<std::size_t>(length);
    return result;
}

bool validateHelloResult(const nlohmann::json& result, std::string& error) {
    error.clear();
    if (!result.is_object() ||
        !onlyKeys(result, {"protocolVersion", "helperVersion", "platform",
                           "input_routes", "methods", "coordinate_space",
                           "session_locked"})) {
        error = "hello: invalid fields";
        return false;
    }
    if (!result.contains("protocolVersion") ||
        !result["protocolVersion"].is_number_unsigned() ||
        result["protocolVersion"].get<std::uint32_t>() != kProtocolVersion) {
        error = "hello: incompatible protocolVersion";
        return false;
    }
    if (!result.contains("helperVersion") || !result["helperVersion"].is_string() ||
        result["helperVersion"].get<std::string>().empty()) {
        error = "hello: missing helperVersion";
        return false;
    }
    if (!result.contains("platform") || result["platform"] != "windows") {
        error = "hello: platform must be windows";
        return false;
    }
    if (!result.contains("input_routes") || !result["input_routes"].is_array() ||
        result["input_routes"].size() != 1 || result["input_routes"][0] != "window_messages") {
        error = "hello: input_routes must be exactly [window_messages]";
        return false;
    }
    if (!result.contains("coordinate_space") ||
        result["coordinate_space"] != "screenshot_pixels") {
        error = "hello: coordinate_space must be screenshot_pixels";
        return false;
    }
    if (!result.contains("session_locked") || !result["session_locked"].is_boolean()) {
        error = "hello: session_locked bool required";
        return false;
    }
    if (!result.contains("methods") || !result["methods"].is_array()) {
        error = "hello: methods array required";
        return false;
    }
    std::set<std::string> actual;
    for (const auto& method : result["methods"]) {
        if (!method.is_string()) { error = "hello: method name must be string"; return false; }
        if (!actual.insert(method.get<std::string>()).second) {
            error = "hello: duplicate method";
            return false;
        }
    }
    const std::set<std::string> expected = {
        "hello", "list_windows", "screenshot", "click", "scroll",
        "type_text", "press_key", "shutdown", "cancel"};
    if (actual != expected) {
        error = "hello: method set mismatch";
        return false;
    }
    return true;
}

} // namespace CLF::CLFCua
