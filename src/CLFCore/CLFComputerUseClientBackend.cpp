// CLFComputerUseClientBackend.cpp — CUA Manager 的真实 CLFCuaClient 适配（C-high）

#include "CLFCore/CLFComputerUseClientBackend.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cstdint>
#include <string>
#include <utility>

namespace CLF::CLFCore {
namespace {
CLF::CLFCua::CLFCuaCallResult localError(std::string code, std::string message) {
    CLF::CLFCua::CLFCuaCallResult result;
    result.m_ok = false;
    result.m_fromHelper = false;
    result.m_code = std::move(code);
    result.m_message = std::move(message);
    result.m_dispatched = false;
    result.m_uncertain = false;
    return result;
}
} // namespace

CLFComputerUseClientBackend::CLFComputerUseClientBackend() = default;
CLFComputerUseClientBackend::~CLFComputerUseClientBackend() = default;

bool CLFComputerUseClientBackend::cancelActive() {
    const auto result = m_client.cancelActive();
    return result.m_ok && result.m_accepted;
}

CLFCuaBackendStartResult CLFComputerUseClientBackend::start() {
    CLFCuaBackendStartResult result;
    std::string error;
    if (!m_client.start(error)) {
        result.m_ok = false;
        result.m_errorCode = m_client.faultCode();
        if (result.m_errorCode.empty()) result.m_errorCode = "CUA_HELPER_CRASHED";
        result.m_error = error;
        return result;
    }
    result.m_ok = true;
    result.m_helperVersion = m_client.helperVersion();
    result.m_sessionLocked = m_client.sessionLocked();
    return result;
}

CLFCuaBackendShutdownResult CLFComputerUseClientBackend::shutdown() {
    CLFCuaBackendShutdownResult result;
    std::string error;
    if (!m_client.shutdown(error)) {
        result.m_ok = false;
        result.m_errorCode = m_client.faultCode();
        if (result.m_errorCode.empty()) result.m_errorCode = "CUA_TIMEOUT";
        result.m_error = error;
        return result;
    }
    result.m_ok = true;
    return result;
}

CLF::CLFCua::CLFCuaCallResult CLFComputerUseClientBackend::call(CLF::CLFCua::CLFCuaMethod method,
                                                                  const nlohmann::json& params) {
    if (method != CLF::CLFCua::CLFCuaMethod::Scroll) return m_client.execute(method, params);
    // Manager canonical scroll: x/y 为真实客户坐标；helper 线协议需要 screen_x/screen_y。
    int x = 0, y = 0, deltaX = 0, deltaY = 0;
    try {
        if (!params.is_object() || !params.contains("window_id") || !params["window_id"].is_string())
            return localError("CUA_INVALID_PARAMS", "scroll missing window_id");
        if (!params.contains("x") || !params.contains("y") || !params.contains("delta_x") ||
            !params.contains("delta_y"))
            return localError("CUA_INVALID_PARAMS", "scroll missing coordinates");
        x = params["x"].get<int>();
        y = params["y"].get<int>();
        deltaX = params["delta_x"].get<int>();
        deltaY = params["delta_y"].get<int>();
        const std::string rawId = params["window_id"].get<std::string>();
#ifdef _WIN32
        if (rawId.size() < 3 || rawId[0] != '0' || (rawId[1] != 'x' && rawId[1] != 'X'))
            return localError("CUA_INVALID_PARAMS", "scroll invalid window_id");
        std::size_t consumed = 0;
        const unsigned long long value = std::stoull(rawId, &consumed, 16);
        if (consumed != rawId.size() || value == 0) return localError("CUA_WINDOW_INVALID", "scroll invalid window handle");
        const HWND hwnd = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(value));
        if (!IsWindow(hwnd)) return localError("CUA_WINDOW_INVALID", "scroll window no longer exists");
        POINT screenPoint{x, y};
        if (!ClientToScreen(hwnd, &screenPoint))
            return localError("CUA_WINDOW_INVALID", "scroll ClientToScreen failed");
        const nlohmann::json helperParams{{"window_id", rawId}, {"delta_x", deltaX}, {"delta_y", deltaY},
                                          {"screen_x", static_cast<int>(screenPoint.x)},
                                          {"screen_y", static_cast<int>(screenPoint.y)}};
        return m_client.execute(method, helperParams);
#else
        (void)rawId;
        return localError("CUA_UNSUPPORTED", "scroll screen mapping is Windows-only");
#endif
    } catch (const std::exception& e) {
        return localError("CUA_INVALID_PARAMS", e.what());
    }
}

} // namespace CLF::CLFCore
