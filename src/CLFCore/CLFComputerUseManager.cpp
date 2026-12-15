// CLFComputerUseManager.cpp — CUA Manager 生命周期/gate 首切片（C-high）

#include "CLFCore/CLFComputerUseManager.hpp"

#include <exception>
#include <random>
#include <stdexcept>
#include <utility>

namespace CLF::CLFCore {
namespace {
std::string randomListingNonce() {
    static constexpr char kHex[] = "0123456789abcdef";
    std::random_device device;
    std::string nonce;
    nonce.reserve(32);
    for (int i = 0; i < 16; ++i) {
        const unsigned value = static_cast<unsigned>(device()) & 0xFFu;
        nonce.push_back(kHex[value >> 4]);
        nonce.push_back(kHex[value & 0x0Fu]);
    }
    return nonce;
}
} // namespace

CLFComputerUseManager::CLFComputerUseManager(std::shared_ptr<ICLFCuaBackend> backend,
                                             std::shared_ptr<CLF::CLFCua::ICLFCuaClock> clock)
    : m_backend(std::move(backend)), m_clock(std::move(clock)) {
    if (!m_clock) m_clock = std::make_shared<CLF::CLFCua::CLFCuaSteadyClock>();
    m_lastSnapshot = CLFComputerUseUiSnapshot{};
}

CLFComputerUseManager::~CLFComputerUseManager() {
    (void)requestOff();
    std::vector<std::thread> workers;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        workers.swap(m_workers);
    }
    for (auto& worker : workers) {
        if (worker.joinable()) worker.join();
    }
}

void CLFComputerUseManager::setMasterEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_masterEnabled = enabled;
}

void CLFComputerUseManager::setModelVisionCapable(bool capable) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_modelVisionCapable = capable;
}

void CLFComputerUseManager::setVisionEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_visionEnabled = enabled;
}

void CLFComputerUseManager::setHelperPresent(bool present) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_helperPresent = present;
}

CLFComputerUseUiSnapshot CLFComputerUseManager::publishLocked() {
    m_lastSnapshot.m_state = m_state;
    m_lastSnapshot.m_generation = m_generation;
    m_lastSnapshot.m_reasonCode = m_reasonCode;
    m_lastSnapshot.m_observationState = m_observationState;
    m_lastSnapshot.m_deniedCount = m_deniedCount;
    m_lastSnapshot.m_revision = ++m_revision;
    return m_lastSnapshot;
}

void CLFComputerUseManager::deliver(const CLFComputerUseUiSnapshot& snapshot) {
    // 回调不持状态锁；回调串行化并丢弃已过时的旧 revision，避免并发旧回调覆盖新快照。
    std::lock_guard<std::mutex> callbackLock(m_callbackMu);
    if (snapshot.m_revision <= m_lastDeliveredRevision) return;
    m_lastDeliveredRevision = snapshot.m_revision;
    if (m_listener) m_listener(snapshot);
}

void CLFComputerUseManager::setUiListener(std::function<void(const CLFComputerUseUiSnapshot&)> listener) {
    std::lock_guard<std::mutex> lock(m_callbackMu);
    m_listener = std::move(listener);
}

CLFComputerUseOperationResult CLFComputerUseManager::on() {
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_state != CLFComputerUseState::Disabled) {
        return CLFComputerUseOperationResult{false, "CUA_NOT_READY",
                                             "computer use is not disabled; request /computer off first"};
    }
    auto reject = [&](const char* code, const char* message) {
        m_reasonCode = code;
        m_reasonMessage = message;
        const auto snapshot = publishLocked();
        lock.unlock();
        deliver(snapshot);
        return CLFComputerUseOperationResult{false, code, message};
    };
    if (!m_masterEnabled) return reject("CUA_DISABLED", "computer_use.enabled is false");
    if (!m_modelVisionCapable) return reject("CUA_MODEL_UNSUPPORTED", "current model is not vision capable");
    if (!m_visionEnabled) return reject("CUA_VISION_OFF", "image input is off; run /vision on first");
    if (!m_helperPresent) return reject("CUA_UNSUPPORTED", "CLFCuaHelper.exe is missing beside the executable");
    if (!m_backend) return reject("CUA_UNSUPPORTED", "CUA backend is not configured");

    m_state = CLFComputerUseState::Starting;
    ++m_generation;
    m_reasonCode.clear();
    m_reasonMessage.clear();
    m_observationState = CLFComputerUseObservationState::Closed;
    m_deniedCount = 0;
    m_deniedTokens.clear();
    m_observation = CLFComputerUseObservation{};
    m_captureSeq = 0;
    m_windows.clear();
    m_helperVersion.clear();
    m_sessionLocked = false;
    const auto snapshot = publishLocked();
    const std::uint64_t generation = m_generation;
    try {
        m_workers.emplace_back([this, generation] { runStart(generation); });
    } catch (...) {
        m_state = CLFComputerUseState::Faulted;
        m_reasonCode = "CUA_HELPER_CRASHED";
        m_reasonMessage = "failed to start manager worker";
        const auto failed = publishLocked();
        lock.unlock();
        deliver(failed);
        return CLFComputerUseOperationResult{false, m_reasonCode, m_reasonMessage};
    }
    lock.unlock();
    deliver(snapshot);
    return CLFComputerUseOperationResult{true, "", ""};
}

CLFComputerUseOperationResult CLFComputerUseManager::requestOff() {
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_state == CLFComputerUseState::Disabled || m_state == CLFComputerUseState::Stopping) {
        return CLFComputerUseOperationResult{true, "", ""};
    }
    m_state = CLFComputerUseState::Stopping;
    ++m_generation;
    m_reasonCode.clear();
    m_reasonMessage.clear();
    m_observationState = CLFComputerUseObservationState::Closed;
    m_deniedCount = 0;
    m_deniedTokens.clear();
    m_observation = CLFComputerUseObservation{};
    m_windows.clear();
    const auto snapshot = publishLocked();
    const std::uint64_t generation = m_generation;
    try {
        m_workers.emplace_back([this, generation] { runStop(generation); });
    } catch (...) {
        m_state = CLFComputerUseState::Faulted;
        m_reasonCode = "CUA_TIMEOUT";
        m_reasonMessage = "failed to start shutdown worker";
        const auto failed = publishLocked();
        lock.unlock();
        deliver(failed);
        return CLFComputerUseOperationResult{false, m_reasonCode, m_reasonMessage};
    }
    lock.unlock();
    deliver(snapshot);
    return CLFComputerUseOperationResult{true, "", ""};
}

void CLFComputerUseManager::runStart(std::uint64_t generation) {
    CLFCuaBackendStartResult result;
    try {
        result = m_backend ? m_backend->start()
                           : CLFCuaBackendStartResult{false, "", false, "CUA_UNSUPPORTED", "backend missing"};
    } catch (const std::exception& e) {
        result = CLFCuaBackendStartResult{false, "", false, "CUA_HELPER_CRASHED", e.what()};
    } catch (...) {
        result = CLFCuaBackendStartResult{false, "", false, "CUA_HELPER_CRASHED", "backend exception"};
    }
    CLFComputerUseUiSnapshot snapshot;
    bool publish = false;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state != CLFComputerUseState::Starting || m_generation != generation) return;
        if (result.m_ok) {
            m_state = CLFComputerUseState::Ready;
            m_helperVersion = result.m_helperVersion;
            m_sessionLocked = result.m_sessionLocked;
            m_reasonCode.clear();
            m_reasonMessage.clear();
        } else {
            m_state = CLFComputerUseState::Faulted;
            m_reasonCode = result.m_errorCode.empty() ? "CUA_HELPER_CRASHED" : result.m_errorCode;
            m_reasonMessage = result.m_error;
            m_observationState = CLFComputerUseObservationState::Closed;
            m_observation = CLFComputerUseObservation{};
            m_deniedTokens.clear();
            m_deniedCount = 0;
        }
        snapshot = publishLocked();
        publish = true;
    }
    if (publish) deliver(snapshot);
}

void CLFComputerUseManager::runStop(std::uint64_t generation) {
    CLFCuaBackendShutdownResult result;
    try {
        result = m_backend ? m_backend->shutdown()
                           : CLFCuaBackendShutdownResult{false, "CUA_UNSUPPORTED", "backend missing"};
    } catch (const std::exception& e) {
        result = CLFCuaBackendShutdownResult{false, "CUA_TIMEOUT", e.what()};
    } catch (...) {
        result = CLFCuaBackendShutdownResult{false, "CUA_TIMEOUT", "backend exception"};
    }
    CLFComputerUseUiSnapshot snapshot;
    bool publish = false;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state != CLFComputerUseState::Stopping || m_generation != generation) return;
        if (result.m_ok) {
            m_state = CLFComputerUseState::Disabled;
            m_helperVersion.clear();
            m_sessionLocked = false;
            m_reasonCode.clear();
            m_reasonMessage.clear();
        } else {
            m_state = CLFComputerUseState::Faulted;
            m_reasonCode = result.m_errorCode.empty() ? "CUA_TIMEOUT" : result.m_errorCode;
            m_reasonMessage = result.m_error;
        }
        m_observationState = CLFComputerUseObservationState::Closed;
        m_observation = CLFComputerUseObservation{};
        m_deniedTokens.clear();
        m_windows.clear();
        m_deniedCount = 0;
        snapshot = publishLocked();
        publish = true;
    }
    if (publish) deliver(snapshot);
}

CLFComputerUseListResult CLFComputerUseManager::listWindows() {
    CLFComputerUseListResult out;
    std::lock_guard<std::mutex> callLock(m_callMu);
    std::uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state == CLFComputerUseState::Disabled) {
            out.m_errorCode = "CUA_DISABLED";
            out.m_message = "computer use is off";
            return out;
        }
        if (m_state != CLFComputerUseState::Ready) {
            out.m_errorCode = "CUA_NOT_READY";
            out.m_message = "computer use is not ready";
            return out;
        }
        if (!m_masterEnabled) {
            out.m_errorCode = "CUA_DISABLED";
            out.m_message = "computer_use.enabled is false";
            return out;
        }
        generation = m_generation;
    }

    CLF::CLFCua::CLFCuaCallResult reply;
    try {
        reply = m_backend ? m_backend->call(CLF::CLFCua::CLFCuaMethod::ListWindows,
                                            nlohmann::json::object())
                          : CLF::CLFCua::CLFCuaCallResult{};
    } catch (...) {
        reply = CLF::CLFCua::CLFCuaCallResult{};
        reply.m_faulted = true;
        reply.m_code = "CUA_HELPER_CRASHED";
        reply.m_message = "backend list_windows exception";
    }
    if (!reply.m_ok) {
        out.m_ok = false;
        out.m_errorCode = reply.m_code.empty() ? "CUA_NOT_READY" : reply.m_code;
        out.m_message = reply.m_message;
        if (reply.m_faulted) {
            CLFComputerUseUiSnapshot snapshot;
            {
                std::lock_guard<std::mutex> lock(m_mu);
                if (m_state == CLFComputerUseState::Ready && m_generation == generation) {
                    m_state = CLFComputerUseState::Faulted;
                    m_reasonCode = out.m_errorCode;
                    m_reasonMessage = out.m_message;
                    m_observationState = CLFComputerUseObservationState::Closed;
                    m_observation = CLFComputerUseObservation{};
                    m_deniedCount = 0;
                    m_deniedTokens.clear();
                    m_windows.clear();
                    snapshot = publishLocked();
                } else {
                    return out;
                }
            }
            deliver(snapshot);
        }
        return out;
    }

    try {
        const auto& result = reply.m_frame.m_result;
        if (!result.is_object() || !result.contains("windows") || !result["windows"].is_array())
            throw std::runtime_error("list_windows result missing windows array");
        const auto& rawWindows = result["windows"];
        if (rawWindows.size() > 100u) throw std::runtime_error("list_windows exceeded 100 entries");
        const std::string nonce = randomListingNonce();
        std::map<std::string, RawWindow> fresh;
        nlohmann::json publicWindows = nlohmann::json::array();
        std::size_t sequence = 0;
        for (const auto& entry : rawWindows) {
            if (!entry.is_object()) throw std::runtime_error("invalid list_windows entry");
            const std::string rawId = entry.value("window_id", std::string());
            if (rawId.empty()) throw std::runtime_error("list_windows entry missing window_id");
            RawWindow window;
            window.m_rawId = rawId;
            window.m_pid = entry.value("pid", std::uint64_t{0});
            window.m_title = entry.value("title", std::string());
            window.m_app = entry.value("app", std::string());
            window.m_clientWidth = entry.value("client_width", 0);
            window.m_clientHeight = entry.value("client_height", 0);
            window.m_minimized = entry.value("minimized", false);
            ++sequence;
            const std::string token = nonce + ":" + std::to_string(sequence);
            fresh.emplace(token, std::move(window));
            const auto& stored = fresh.at(token);
            publicWindows.push_back({{"window_id", token},
                                     {"title", stored.m_title},
                                     {"app", stored.m_app},
                                     {"pid", stored.m_pid},
                                     {"client_width", stored.m_clientWidth},
                                     {"client_height", stored.m_clientHeight},
                                     {"minimized", stored.m_minimized}});
        }

        std::string platform = "windows";
        nlohmann::json routes = nlohmann::json::array({"window_messages"});
        bool locked = false;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            locked = m_sessionLocked;
        }
        if (result.contains("environment") && result["environment"].is_object()) {
            const auto& environment = result["environment"];
            if (environment.contains("platform") && environment["platform"].is_string())
                platform = environment["platform"].get<std::string>();
            if (environment.contains("input_routes") && environment["input_routes"].is_array())
                routes = environment["input_routes"];
            if (environment.contains("session_locked") && environment["session_locked"].is_boolean())
                locked = environment["session_locked"].get<bool>();
        }
        if (platform != "windows" || routes != nlohmann::json::array({"window_messages"})) {
            throw std::runtime_error("list_windows environment mismatch");
        }
        const nlohmann::json publicEnvironment{{"platform", platform},
                                               {"input_routes", routes},
                                               {"session_locked", locked}};

        CLFComputerUseUiSnapshot snapshot;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            if (m_state != CLFComputerUseState::Ready || m_generation != generation) {
                out.m_ok = false;
                out.m_errorCode = "CUA_NOT_READY";
                out.m_message = "computer use state changed during list_windows";
                return out;
            }
            m_windows = std::move(fresh);
            m_observationState = CLFComputerUseObservationState::Closed;
            m_observation = CLFComputerUseObservation{};
            m_deniedCount = 0;
            m_deniedTokens.clear();
            m_sessionLocked = locked;
            snapshot = publishLocked();
        }
        deliver(snapshot);
        out.m_ok = true;
        out.m_json = {{"cua", true}, {"status", "ok"},
                      {"environment", publicEnvironment},
                      {"windows", std::move(publicWindows)}};
        return out;
    } catch (const std::exception& e) {
        out.m_ok = false;
        out.m_errorCode = "CUA_PROTOCOL_ERROR";
        out.m_message = e.what();
        return out;
    }
}

void CLFComputerUseManager::setConfirmHandler(CLFComputerUseConfirmHandler handler) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_confirm = std::move(handler);
}

CLFComputerUseObservation CLFComputerUseManager::observation() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_observation;
}

void CLFComputerUseManager::onImageGateChanged() {
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_observationState == CLFComputerUseObservationState::Closed && m_observation.m_state ==
            CLFComputerUseObservationState::Closed) {
        return;
    }
    m_observation = CLFComputerUseObservation{};
    m_observationState = CLFComputerUseObservationState::Closed;
    const auto snapshot = publishLocked();
    lock.unlock();
    deliver(snapshot);
}

CLFComputerUseToolResult CLFComputerUseManager::screenshot(const std::string& windowToken) {
    CLFComputerUseToolResult out;
    const auto fail = [&out](std::string code, std::string message) {
        out.m_ok = false;
        out.m_errorCode = std::move(code);
        out.m_message = std::move(message);
        out.m_json = {{"cua", true}, {"status", "error"}, {"error_code", out.m_errorCode},
                      {"error", out.m_message}};
        return out;
    };
    std::lock_guard<std::mutex> confirmLock(m_confirmMu);

    CLFComputerUseConfirmHandler confirm;
    CLFComputerUseConfirmRequest request;
    std::uint64_t generation = 0;
    RawWindow raw;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state == CLFComputerUseState::Disabled)
            return fail("CUA_DISABLED", "computer use is off");
        if (m_state != CLFComputerUseState::Ready)
            return fail("CUA_NOT_READY", "computer use is not ready");
        if (!m_masterEnabled) return fail("CUA_DISABLED", "computer_use.enabled is false");
        if (!m_modelVisionCapable) return fail("CUA_MODEL_UNSUPPORTED", "current model is not vision capable");
        if (!m_visionEnabled) return fail("CUA_VISION_OFF", "image input is off; run /vision on first");
        const auto it = m_windows.find(windowToken);
        if (it == m_windows.end()) return fail("CUA_WINDOW_INVALID", "unknown or expired window token");
        if (m_deniedTokens.count(windowToken) != 0)
            return fail("CUA_ACCESS_DENIED", "confirmation was already denied for this window token");
        generation = m_generation;
        raw = it->second;
        request.m_windowToken = windowToken;
        request.m_title = raw.m_title;
        request.m_app = raw.m_app;
        request.m_pid = raw.m_pid;
        request.m_action = "screenshot";
        confirm = m_confirm;
    }

    const CLFCuaConfirmDecision decision = confirm ? confirm(request) : CLFCuaConfirmDecision::Deny;
    if (decision != CLFCuaConfirmDecision::Allow) {
        CLFComputerUseUiSnapshot snapshot;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            if (m_state == CLFComputerUseState::Ready && m_generation == generation &&
                m_windows.count(windowToken) != 0) {
                m_deniedTokens.insert(windowToken);
                m_deniedCount = m_deniedTokens.size();
                snapshot = publishLocked();
                changed = true;
            }
        }
        if (changed) deliver(snapshot);
        return fail("CUA_ACCESS_DENIED",
                    decision == CLFCuaConfirmDecision::Timeout ? "confirmation timed out" : "confirmation denied");
    }

    CLFComputerUseUiSnapshot closedSnapshot;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state == CLFComputerUseState::Disabled)
            return fail("CUA_DISABLED", "computer use was turned off during confirmation");
        if (m_state != CLFComputerUseState::Ready)
            return fail("CUA_NOT_READY", "computer use is not ready");
        if (m_generation != generation)
            return fail("CUA_NOT_READY", "generation changed during confirmation");
        if (!m_masterEnabled) return fail("CUA_DISABLED", "computer_use.enabled is false");
        if (!m_modelVisionCapable) return fail("CUA_MODEL_UNSUPPORTED", "current model is not vision capable");
        if (!m_visionEnabled) return fail("CUA_VISION_OFF", "image input is off; run /vision on first");
        const auto it = m_windows.find(windowToken);
        if (it == m_windows.end()) return fail("CUA_WINDOW_INVALID", "window listing changed during confirmation");
        raw = it->second;
        // 允许返回且全部复验仍成立：本次确认只消费在这一次采集尝试上。先 Close 旧观察。
        m_observation = CLFComputerUseObservation{};
        m_observationState = CLFComputerUseObservationState::Closed;
        closedSnapshot = publishLocked();
    }
    deliver(closedSnapshot);

    const std::string attemptNonce = randomListingNonce();
    const std::string fileName = "cua-" + attemptNonce + ".png";
    CLF::CLFCua::CLFCuaCallResult reply;
    {
        std::lock_guard<std::mutex> callLock(m_callMu);
        try {
            reply = m_backend ? m_backend->call(
                                    CLF::CLFCua::CLFCuaMethod::Screenshot,
                                    nlohmann::json{{"window_id", raw.m_rawId}, {"file_name", fileName}})
                              : CLF::CLFCua::CLFCuaCallResult{};
        } catch (...) {
            reply = CLF::CLFCua::CLFCuaCallResult{};
            reply.m_faulted = true;
            reply.m_code = "CUA_HELPER_CRASHED";
            reply.m_message = "backend screenshot exception";
        }
    }
    if (!reply.m_ok) {
        const std::string code = reply.m_code.empty() ? "CUA_CAPTURE_FAILED" : reply.m_code;
        const std::string message = reply.m_message;
        if (reply.m_faulted) {
            CLFComputerUseUiSnapshot snapshot;
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(m_mu);
                if (m_state == CLFComputerUseState::Ready && m_generation == generation) {
                    m_state = CLFComputerUseState::Faulted;
                    m_reasonCode = code;
                    m_reasonMessage = message;
                    m_windows.clear();
                    m_deniedTokens.clear();
                    m_deniedCount = 0;
                    m_observation = CLFComputerUseObservation{};
                    m_observationState = CLFComputerUseObservationState::Closed;
                    snapshot = publishLocked();
                    changed = true;
                }
            }
            if (changed) deliver(snapshot);
        }
        return fail(code, message);
    }

    try {
        const auto& result = reply.m_frame.m_result;
        if (!result.is_object()) throw std::runtime_error("screenshot result not object");
        const std::string path = result.value("path", std::string());
        const std::string mime = result.value("mime", std::string());
        const std::uint64_t sizeBytes = result.value("size", std::uint64_t{0});
        const int shotW = result.value("width", 0);
        const int shotH = result.value("height", 0);
        const int clientW = result.value("client_width", raw.m_clientWidth);
        const int clientH = result.value("client_height", raw.m_clientHeight);
        const int dpi = result.value("dpi", 96);
        const bool scaled = result.value("scaled", false);
        if (path.empty() || mime != "image/png" || sizeBytes == 0u || shotW <= 0 || shotH <= 0 ||
            clientW <= 0 || clientH <= 0 || dpi <= 0)
            throw std::runtime_error("screenshot result missing/invalid metadata");

        CLFComputerUseObservation observation;
        CLFComputerUseUiSnapshot snapshot;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            if (m_state != CLFComputerUseState::Ready || m_generation != generation ||
                m_windows.count(windowToken) == 0) {
                return fail("CUA_NOT_READY", "state or window listing changed during capture; late capture ignored");
            }
            ++m_captureSeq;
            observation.m_state = CLFComputerUseObservationState::Captured;
            observation.m_captureSeq = m_captureSeq;
            observation.m_captureId = "c:" + attemptNonce + ":" + std::to_string(m_captureSeq);
            observation.m_windowToken = windowToken;
            observation.m_pngPath = path;
            observation.m_pngSizeBytes = sizeBytes;
            observation.m_shotWidth = shotW;
            observation.m_shotHeight = shotH;
            observation.m_clientWidth = clientW;
            observation.m_clientHeight = clientH;
            observation.m_dpi = dpi;
            observation.m_scaled = scaled;
            m_observation = observation;
            m_observationState = CLFComputerUseObservationState::Captured;
            snapshot = publishLocked();
        }
        deliver(snapshot);
        out.m_ok = true;
        out.m_errorCode.clear();
        out.m_message.clear();
        out.m_json = {{"cua", true},
                      {"status", "captured"},
                      {"capture_id", observation.m_captureId},
                      {"window_id", windowToken},
                      {"image", {{"media_type", "image/png"},
                                 {"width", shotW},
                                 {"height", shotH},
                                 {"client_width", clientW},
                                 {"client_height", clientH},
                                 {"dpi", dpi},
                                 {"scaled", scaled}}}};
        return out;
    } catch (const std::exception& e) {
        return fail("CUA_PROTOCOL_ERROR", e.what());
    }
}

void CLFComputerUseManager::onImagesDelivered(const CLFImageDeliveryManifest& manifest,
                                               std::uint64_t responseId) {
    if (responseId == 0) return;
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_state != CLFComputerUseState::Ready) return;
    if (m_observation.m_state != CLFComputerUseObservationState::Captured) return;
    const std::uint64_t generation = m_generation;
    for (const auto& item : manifest.m_items) {
        if (item.m_captureTag.m_generation != generation ||
            item.m_captureTag.m_captureSeq != m_observation.m_captureSeq)
            continue;
        if (item.m_ref.m_source != "tool:computer_screenshot") continue;
        if (item.m_ref.m_path != m_observation.m_pngPath) continue;
        if (item.m_ref.m_mimeType != "image/png") continue;
        if (item.m_ref.m_sizeBytes != m_observation.m_pngSizeBytes) continue;
        m_observation.m_state = CLFComputerUseObservationState::Armed;
        m_observation.m_boundResponseId = responseId;
        m_observationState = CLFComputerUseObservationState::Armed;
        const auto snapshot = publishLocked();
        lock.unlock();
        deliver(snapshot);
        return;
    }
}

void CLFComputerUseManager::onResponseFinished(std::uint64_t responseId) {
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_observation.m_state != CLFComputerUseObservationState::Armed ||
        m_observation.m_boundResponseId != responseId)
        return;
    m_observation = CLFComputerUseObservation{};
    m_observationState = CLFComputerUseObservationState::Closed;
    const auto snapshot = publishLocked();
    lock.unlock();
    deliver(snapshot);
}

void CLFComputerUseManager::onTurnEnded(CLFImageTurnEndReason reason) {
    (void)reason;
    std::unique_lock<std::mutex> lock(m_mu);
    if (m_observation.m_state == CLFComputerUseObservationState::Closed &&
        m_observationState == CLFComputerUseObservationState::Closed)
        return;
    m_observation = CLFComputerUseObservation{};
    m_observationState = CLFComputerUseObservationState::Closed;
    const auto snapshot = publishLocked();
    lock.unlock();
    deliver(snapshot);
}

CLFComputerUseState CLFComputerUseManager::state() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_state;
}

CLFComputerUseUiSnapshot CLFComputerUseManager::snapshot() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_lastSnapshot;
}

std::string CLFComputerUseManager::helperVersion() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_helperVersion;
}

bool CLFComputerUseManager::sessionLocked() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_sessionLocked;
}

} // namespace CLF::CLFCore
