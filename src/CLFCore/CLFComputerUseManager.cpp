// CLFComputerUseManager.cpp — CUA Manager 生命周期/gate 首切片（C-high）

#include "CLFCore/CLFComputerUseManager.hpp"

#include <exception>
#include <initializer_list>
#include <limits>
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

bool onlyKeys(const nlohmann::json& object, std::initializer_list<const char*> allowed) {
    if (!object.is_object()) return false;
    for (auto it = object.begin(); it != object.end(); ++it) {
        bool found = false;
        for (const char* key : allowed) {
            if (it.key() == key) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}

bool intValue(const nlohmann::json& value, int& out) {
    if (value.is_number_unsigned()) {
        const auto v = value.get<std::uint64_t>();
        if (v > static_cast<std::uint64_t>((std::numeric_limits<int>::max)())) return false;
        out = static_cast<int>(v);
        return true;
    }
    if (value.is_number_integer()) {
        const auto v = value.get<std::int64_t>();
        if (v < static_cast<std::int64_t>((std::numeric_limits<int>::min)()) ||
            v > static_cast<std::int64_t>((std::numeric_limits<int>::max)())) return false;
        out = static_cast<int>(v);
        return true;
    }
    return false;
}

bool intField(const nlohmann::json& object, const char* key, int& out) {
    auto it = object.find(key);
    return it != object.end() && intValue(*it, out);
}

std::string canonicalKeyName(const std::string& name) {
    if (name.size() == 1) {
        const char c = name[0];
        if (c >= 'A' && c <= 'Z') return name;
        if (c >= 'a' && c <= 'z') return std::string(1, static_cast<char>(c - 'a' + 'A'));
        if (c >= '0' && c <= '9') return name;
        return {};
    }
    std::string lower = name;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (lower == "enter") return "Enter";
    if (lower == "esc" || lower == "escape") return "Escape";
    if (lower == "tab") return "Tab";
    if (lower == "space") return "Space";
    if (lower == "backspace") return "Backspace";
    if (lower == "delete") return "Delete";
    if (lower == "insert") return "Insert";
    if (lower == "home") return "Home";
    if (lower == "end") return "End";
    if (lower == "pageup") return "PageUp";
    if (lower == "pagedown") return "PageDown";
    if (lower == "up" || lower == "arrowup") return "ArrowUp";
    if (lower == "down" || lower == "arrowdown") return "ArrowDown";
    if (lower == "left" || lower == "arrowleft") return "ArrowLeft";
    if (lower == "right" || lower == "arrowright") return "ArrowRight";
    if (lower.size() >= 2 && lower.size() <= 3 && lower[0] == 'f') {
        if (lower[1] == '0') return {};
        int n = 0;
        for (std::size_t i = 1; i < lower.size(); ++i) {
            if (lower[i] < '0' || lower[i] > '9') return {};
            n = n * 10 + (lower[i] - '0');
        }
        if (n >= 1 && n <= 12) return "F" + std::to_string(n);
    }
    return {};
}

// 1..2048 个 Unicode BMP 可打印码点；拒绝 C0/C1、DEL、代理、非 BMP(四字节)、非法/截断 UTF-8。
bool validBmpText(const std::string& text) {
    if (text.empty()) return false;
    std::size_t count = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        const auto b0 = static_cast<unsigned char>(text[i]);
        unsigned int cp = 0;
        if (b0 < 0x80) {
            if (b0 < 0x20 || b0 == 0x7F) return false;
            cp = b0;
            ++i;
        } else if ((b0 & 0xE0) == 0xC0) {
            if (i + 1 >= text.size()) return false;
            const auto b1 = static_cast<unsigned char>(text[i + 1]);
            if ((b1 & 0xC0) != 0x80) return false;
            cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
            if (cp < 0x80 || (cp >= 0x80 && cp <= 0x9F)) return false;
            i += 2;
        } else if ((b0 & 0xF0) == 0xE0) {
            if (i + 2 >= text.size()) return false;
            const auto b1 = static_cast<unsigned char>(text[i + 1]);
            const auto b2 = static_cast<unsigned char>(text[i + 2]);
            if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return false;
            cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
            if (cp < 0x800 || cp > 0xFFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else {
            return false; // 非 BMP 四字节或非法续字节
        }
        (void)cp;
        ++count;
        if (count > 2048) return false;
    }
    return count >= 1;
}

struct PreparedInput {
    CLF::CLFCua::CLFCuaMethod m_method = CLF::CLFCua::CLFCuaMethod::Click;
    nlohmann::json m_params = nlohmann::json::object();
};

bool isInsideShot(int x, int y, const CLFComputerUseObservation& obs) {
    return x >= 0 && y >= 0 && x < obs.m_shotWidth && y < obs.m_shotHeight;
}

bool prepareInput(const std::string& action, const nlohmann::json& args, const std::string& rawId,
                  const CLFComputerUseObservation& obs, PreparedInput& out,
                  std::string& errorCode, std::string& errorMessage) {
    const auto fail = [&](const char* code, const char* message) {
        errorCode = code;
        errorMessage = message;
        return false;
    };
    if (!args.is_object()) return fail("CUA_INPUT_UNSUPPORTED", "arguments must be an object");
    if (action == "click") {
        if (!onlyKeys(args, {"x", "y", "button", "count"}))
            return fail("CUA_INPUT_UNSUPPORTED", "unexpected click field");
        int x = 0, y = 0;
        if (!intField(args, "x", x) || !intField(args, "y", y))
            return fail("CUA_INPUT_UNSUPPORTED", "click x/y integer required");
        if (!isInsideShot(x, y, obs))
            return fail("CUA_COORDINATES_OUT_OF_RANGE", "click point outside captured screenshot");
        std::string button = "left";
        if (args.contains("button")) {
            if (!args["button"].is_string()) return fail("CUA_INPUT_UNSUPPORTED", "button must be string");
            button = args["button"].get<std::string>();
            if (button != "left" && button != "right" && button != "middle")
                return fail("CUA_INPUT_UNSUPPORTED", "button must be left/right/middle");
        }
        int count = 1;
        if (args.contains("count") && !intField(args, "count", count))
            return fail("CUA_INPUT_UNSUPPORTED", "count must be integer");
        if (!((button == "left" && (count == 1 || count == 2)) ||
              (button != "left" && count == 1)))
            return fail("CUA_INPUT_UNSUPPORTED", "only left supports count 2");
        const int realX = static_cast<int>((static_cast<std::int64_t>(x) * obs.m_clientWidth) / obs.m_shotWidth);
        const int realY = static_cast<int>((static_cast<std::int64_t>(y) * obs.m_clientHeight) / obs.m_shotHeight);
        out.m_method = CLF::CLFCua::CLFCuaMethod::Click;
        out.m_params = {{"window_id", rawId}, {"x", realX}, {"y", realY}, {"button", button}, {"count", count}};
        return true;
    }
    if (action == "scroll") {
        if (!onlyKeys(args, {"x", "y", "delta_x", "delta_y"}))
            return fail("CUA_INPUT_UNSUPPORTED", "unexpected scroll field");
        int x = 0, y = 0, dx = 0, dy = 0;
        if (!intField(args, "x", x) || !intField(args, "y", y) || !intField(args, "delta_x", dx) ||
            !intField(args, "delta_y", dy))
            return fail("CUA_INPUT_UNSUPPORTED", "scroll requires integer x/y/delta_x/delta_y");
        if (!isInsideShot(x, y, obs))
            return fail("CUA_COORDINATES_OUT_OF_RANGE", "scroll point outside captured screenshot");
        if (dx < -10 || dx > 10 || dy < -10 || dy > 10)
            return fail("CUA_INPUT_UNSUPPORTED", "scroll delta must be within -10..10");
        if (dx == 0 && dy == 0) return fail("CUA_INPUT_UNSUPPORTED", "scroll delta must be non-zero");
        const int realX = static_cast<int>((static_cast<std::int64_t>(x) * obs.m_clientWidth) / obs.m_shotWidth);
        const int realY = static_cast<int>((static_cast<std::int64_t>(y) * obs.m_clientHeight) / obs.m_shotHeight);
        out.m_method = CLF::CLFCua::CLFCuaMethod::Scroll;
        out.m_params = {{"window_id", rawId}, {"x", realX}, {"y", realY}, {"delta_x", dx}, {"delta_y", dy}};
        return true;
    }
    if (action == "type_text") {
        if (!onlyKeys(args, {"text"}) || !args.contains("text") || !args["text"].is_string())
            return fail("CUA_INPUT_UNSUPPORTED", "type_text requires only a text string");
        const std::string text = args["text"].get<std::string>();
        if (!validBmpText(text))
            return fail("CUA_INPUT_UNSUPPORTED", "text must be 1..2048 printable BMP characters");
        out.m_method = CLF::CLFCua::CLFCuaMethod::TypeText;
        out.m_params = {{"window_id", rawId}, {"text", text}};
        return true;
    }
    if (action == "press_key") {
        if (!onlyKeys(args, {"key"}) || !args.contains("key") || !args["key"].is_string())
            return fail("CUA_INPUT_UNSUPPORTED", "press_key requires only a key string");
        const std::string key = canonicalKeyName(args["key"].get<std::string>());
        if (key.empty()) return fail("CUA_INPUT_UNSUPPORTED", "single whitelisted key only");
        out.m_method = CLF::CLFCua::CLFCuaMethod::PressKey;
        out.m_params = {{"window_id", rawId}, {"key", key}};
        return true;
    }
    return fail("CUA_INPUT_UNSUPPORTED", "unknown input action");
}

CLFComputerUseToolResult mapInputSuccess(const std::string& action, const std::string& token) {
    CLFComputerUseToolResult out;
    out.m_ok = true;
    out.m_json = {{"cua", true}, {"status", "dispatched_unverified"}, {"dispatched", true},
                  {"uncertain", false}, {"action", action}, {"window_id", token},
                  {"note", "请重新截图确认"}};
    return out;
}

CLFComputerUseToolResult mapInputFailure(const std::string& action, const std::string& token,
                                         const CLF::CLFCua::CLFCuaCallResult& reply) {
    CLFComputerUseToolResult out;
    out.m_ok = false;
    std::string code = reply.m_code;
    if (code.empty()) code = reply.m_faulted ? "CUA_HELPER_CRASHED" : "CUA_INPUT_FAILED";
    out.m_errorCode = code;
    out.m_message = reply.m_message;
    const bool dispatchedTrue = reply.m_dispatched.has_value() && *reply.m_dispatched;
    const bool uncertainLike = reply.m_uncertain || dispatchedTrue;
    std::string status;
    if (uncertainLike) {
        status = dispatchedTrue ? "partial" : "uncertain";
    } else if (code == "CUA_CANCELLED") {
        status = "cancelled";
    } else if (reply.m_faulted || code == "CUA_HELPER_CRASHED" ||
               code == "CUA_PROTOCOL_ERROR") {
        status = "uncertain";
    } else {
        status = "error";
    }
    nlohmann::json json{{"cua", true}, {"status", status}, {"error_code", code},
                        {"action", action}, {"window_id", token}};
    if (status == "uncertain" && !reply.m_dispatched.has_value()) json["dispatched"] = nullptr;
    else if (reply.m_dispatched.has_value()) json["dispatched"] = *reply.m_dispatched;
    else if (status == "error") json["dispatched"] = false;
    if (status != "error" && status != "cancelled") json["uncertain"] = true;
    else json["uncertain"] = false;
    if (reply.m_sentUtf16Units.has_value()) json["sent_utf16_units"] = *reply.m_sentUtf16Units;
    if (!reply.m_message.empty() && status == "error") json["error"] = reply.m_message;
    out.m_json = std::move(json);
    return out;
}
} // namespace

struct CLFComputerUseAttempt::Impl {
    enum class State { Ready, Running, Finished, PreCancelled };
    mutable std::mutex m_mu;
    State m_state = State::Ready;
    std::function<CLFComputerUseToolResult()> m_run;
    std::function<void()> m_cancelBackend;
    std::thread m_cancelThread;
    bool m_cancelRequested = false;
    CLFComputerUseToolResult m_stored;
    CLFComputerUseToolResult m_cancelResult;
    CLFComputerUseToolResult m_pendingCancelResult;

    bool ready() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_state == State::Ready;
    }
    bool cancelRequested() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_cancelRequested || m_state == State::PreCancelled;
    }
    CLFComputerUseToolResult execute() {
        std::function<CLFComputerUseToolResult()> run;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_state == State::Finished || m_state == State::PreCancelled) return m_stored;
            if (m_state == State::Running) {
                CLFComputerUseToolResult busy;
                busy.m_errorCode = "CUA_BUSY";
                busy.m_message = "attempt is already executing";
                busy.m_json = {{"cua", true}, {"status", "error"}, {"error_code", "CUA_BUSY"}};
                return busy;
            }
            m_state = State::Running;
            run = m_run;
        }
        CLFComputerUseToolResult result;
        try {
            result = run ? run() : CLFComputerUseToolResult{};
        } catch (...) {
            result = {};
            result.m_errorCode = "CUA_HELPER_CRASHED";
            result.m_message = "attempt backend exception";
            result.m_json = {{"cua", true}, {"status", "error"}, {"error_code", "CUA_HELPER_CRASHED"}};
        }
        std::thread joinThread;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_stored = result;
            m_state = State::Finished;
            if (m_cancelThread.joinable()) joinThread = std::move(m_cancelThread);
        }
        if (joinThread.joinable()) joinThread.join();
        return result;
    }
    CLFComputerUseToolResult cancel() {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_state == State::Finished || m_state == State::PreCancelled) return m_stored;
        if (m_state == State::Ready) {
            m_state = State::PreCancelled;
            m_stored = m_cancelResult;
            return m_stored;
        }
        if (!m_cancelRequested) {
            m_cancelRequested = true;
            if (m_cancelBackend && !m_cancelThread.joinable()) {
                try {
                    m_cancelThread = std::thread(m_cancelBackend);
                } catch (...) {
                    // 线程创建失败：保持 cancelRequested，后端终态仍由 execute 返回。
                }
            }
        }
        return m_pendingCancelResult;
    }
};

CLFComputerUseAttempt::CLFComputerUseAttempt(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

CLFComputerUseAttempt::~CLFComputerUseAttempt() {
    if (!m_impl) return;
    std::thread joinThread;
    {
        std::lock_guard<std::mutex> lk(m_impl->m_mu);
        if (m_impl->m_cancelThread.joinable()) joinThread = std::move(m_impl->m_cancelThread);
    }
    if (joinThread.joinable()) joinThread.join();
}

bool CLFComputerUseAttempt::ready() const { return m_impl && m_impl->ready(); }
bool CLFComputerUseAttempt::cancelRequested() const {
    return m_impl && m_impl->cancelRequested();
}
CLFComputerUseToolResult CLFComputerUseAttempt::execute() {
    if (!m_impl) {
        CLFComputerUseToolResult result;
        result.m_errorCode = "CUA_NOT_READY";
        result.m_json = {{"cua", true}, {"status", "error"}, {"error_code", "CUA_NOT_READY"}};
        return result;
    }
    return m_impl->execute();
}
CLFComputerUseToolResult CLFComputerUseAttempt::cancel() {
    if (!m_impl) return {};
    return m_impl->cancel();
}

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

std::shared_ptr<CLFComputerUseAttempt> CLFComputerUseManager::prepareScreenshotAttempt(
    const std::string& windowToken) {
    const auto notReady = [](CLFComputerUseToolResult result) {
        auto impl = std::make_shared<CLFComputerUseAttempt::Impl>();
        impl->m_state = CLFComputerUseAttempt::Impl::State::Finished;
        impl->m_stored = std::move(result);
        return std::shared_ptr<CLFComputerUseAttempt>(
            new CLFComputerUseAttempt(std::move(impl)));
    };
    const auto fail = [](std::string code, std::string message) {
        CLFComputerUseToolResult out;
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
            return notReady(fail("CUA_DISABLED", "computer use is off"));
        if (m_state != CLFComputerUseState::Ready)
            return notReady(fail("CUA_NOT_READY", "computer use is not ready"));
        if (!m_masterEnabled) return notReady(fail("CUA_DISABLED", "computer_use.enabled is false"));
        if (!m_modelVisionCapable)
            return notReady(fail("CUA_MODEL_UNSUPPORTED", "current model is not vision capable"));
        if (!m_visionEnabled)
            return notReady(fail("CUA_VISION_OFF", "image input is off; run /vision on first"));
        const auto it = m_windows.find(windowToken);
        if (it == m_windows.end())
            return notReady(fail("CUA_WINDOW_INVALID", "unknown or expired window token"));
        if (m_deniedTokens.count(windowToken) != 0)
            return notReady(fail("CUA_ACCESS_DENIED",
                                 "confirmation was already denied for this window token"));
        generation = m_generation;
        raw = it->second;
        request.m_windowToken = windowToken;
        request.m_title = raw.m_title;
        request.m_app = raw.m_app;
        request.m_pid = raw.m_pid;
        request.m_action = "screenshot";
        confirm = m_confirm;
    }

    struct ScreenshotConfirmPendingGuard {
        std::atomic<bool>& flag;
        explicit ScreenshotConfirmPendingGuard(std::atomic<bool>& f) : flag(f) {
            flag.store(true, std::memory_order_release);
        }
        ~ScreenshotConfirmPendingGuard() { flag.store(false, std::memory_order_release); }
    } confirmPendingGuard(m_inputConfirmPending);
    const CLFCuaConfirmDecision decision = confirm ? confirm(request) : CLFCuaConfirmDecision::Deny;
    if (decision != CLFCuaConfirmDecision::Allow) {
        const bool cancelledByUser = decision == CLFCuaConfirmDecision::Cancel;
        CLFComputerUseUiSnapshot snapshot;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            if (m_state == CLFComputerUseState::Ready && m_generation == generation &&
                m_windows.count(windowToken) != 0) {
                if (!cancelledByUser) {
                    m_deniedTokens.insert(windowToken);
                    m_deniedCount = m_deniedTokens.size();
                }
                snapshot = publishLocked();
                changed = true;
            }
        }
        if (changed) deliver(snapshot);
        if (cancelledByUser) {
            auto result = fail("CUA_CANCELLED", "confirmation cancelled by user");
            result.m_json["status"] = "cancelled";
            result.m_json["dispatched"] = false;
            result.m_json["uncertain"] = false;
            return notReady(std::move(result));
        }
        return notReady(fail("CUA_ACCESS_DENIED",
                             decision == CLFCuaConfirmDecision::Timeout ? "confirmation timed out"
                                                                       : "confirmation denied"));
    }

    CLFComputerUseUiSnapshot closedSnapshot;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state == CLFComputerUseState::Disabled)
            return notReady(fail("CUA_DISABLED", "computer use was turned off during confirmation"));
        if (m_state != CLFComputerUseState::Ready)
            return notReady(fail("CUA_NOT_READY", "computer use is not ready"));
        if (m_generation != generation)
            return notReady(fail("CUA_NOT_READY", "generation changed during confirmation"));
        if (!m_masterEnabled) return notReady(fail("CUA_DISABLED", "computer_use.enabled is false"));
        if (!m_modelVisionCapable)
            return notReady(fail("CUA_MODEL_UNSUPPORTED", "current model is not vision capable"));
        if (!m_visionEnabled)
            return notReady(fail("CUA_VISION_OFF", "image input is off; run /vision on first"));
        const auto it = m_windows.find(windowToken);
        if (it == m_windows.end())
            return notReady(fail("CUA_WINDOW_INVALID", "window listing changed during confirmation"));
        raw = it->second;
        // 通过确认即 Close 旧观察；run 期 execute 才采集，捕获成功后再安装 Captured。
        m_observation = CLFComputerUseObservation{};
        m_observationState = CLFComputerUseObservationState::Closed;
        closedSnapshot = publishLocked();
    }
    deliver(closedSnapshot);

    const std::string attemptNonce = randomListingNonce();
    const std::string fileName = "cua-" + attemptNonce + ".png";
    auto impl = std::make_shared<CLFComputerUseAttempt::Impl>();
    impl->m_cancelResult.m_ok = false;
    impl->m_cancelResult.m_errorCode = "CUA_CANCELLED";
    impl->m_cancelResult.m_message = "cancelled before capture dispatch";
    impl->m_cancelResult.m_json = {{"cua", true}, {"status", "cancelled"}, {"dispatched", false},
                                   {"uncertain", false}, {"error_code", "CUA_CANCELLED"},
                                   {"action", "screenshot"}, {"window_id", windowToken}};
    impl->m_pendingCancelResult = impl->m_cancelResult;
    impl->m_pendingCancelResult.m_json["status"] = "uncertain";
    impl->m_pendingCancelResult.m_json["dispatched"] = nullptr;
    impl->m_pendingCancelResult.m_json["uncertain"] = true;
    impl->m_run = [this, raw, generation, windowToken, attemptNonce, fileName]()
        -> CLFComputerUseToolResult {
        CLFComputerUseToolResult out;
        const auto failOut = [&out](std::string code, std::string message) {
            out.m_ok = false;
            out.m_errorCode = std::move(code);
            out.m_message = std::move(message);
            out.m_json = {{"cua", true}, {"status", "error"}, {"error_code", out.m_errorCode},
                          {"error", out.m_message}};
            return out;
        };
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
            return failOut(code, message);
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
                    m_windows.count(windowToken) == 0)
                    return failOut("CUA_NOT_READY", "state or window listing changed during capture; late capture ignored");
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
            return failOut("CUA_PROTOCOL_ERROR", e.what());
        }
    };
    const auto backend = m_backend;
    impl->m_cancelBackend = [backend]() {
        if (backend) (void)backend->cancelActive();
    };
    return std::shared_ptr<CLFComputerUseAttempt>(new CLFComputerUseAttempt(impl));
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

std::shared_ptr<CLFComputerUseAttempt> CLFComputerUseManager::prepareInputAttempt(
    const std::string& action, const std::string& windowToken, const nlohmann::json& args,
    std::uint64_t responseId) {
    const auto notReady = [](CLFComputerUseToolResult result) {
        auto impl = std::make_shared<CLFComputerUseAttempt::Impl>();
        impl->m_state = CLFComputerUseAttempt::Impl::State::Finished;
        impl->m_stored = std::move(result);
        return std::shared_ptr<CLFComputerUseAttempt>(
            new CLFComputerUseAttempt(std::move(impl)));
    };
    const auto fail = [](std::string code, std::string message) {
        CLFComputerUseToolResult out;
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
    PreparedInput prepared;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state == CLFComputerUseState::Disabled)
            return notReady(fail("CUA_DISABLED", "computer use is off"));
        if (m_state != CLFComputerUseState::Ready)
            return notReady(fail("CUA_NOT_READY", "computer use is not ready"));
        if (!m_masterEnabled) return notReady(fail("CUA_DISABLED", "computer_use.enabled is false"));
        if (!m_modelVisionCapable)
            return notReady(fail("CUA_MODEL_UNSUPPORTED", "current model is not vision capable"));
        if (!m_visionEnabled)
            return notReady(fail("CUA_VISION_OFF", "image input is off; run /vision on first"));
        const auto it = m_windows.find(windowToken);
        if (it == m_windows.end())
            return notReady(fail("CUA_WINDOW_INVALID", "unknown or expired window token"));
        if (m_deniedTokens.count(windowToken) != 0)
            return notReady(fail("CUA_ACCESS_DENIED",
                                 "confirmation was already denied for this window token"));
        if (responseId == 0 || m_observation.m_state != CLFComputerUseObservationState::Armed ||
            m_observation.m_windowToken != windowToken || m_observation.m_boundResponseId != responseId)
            return notReady(fail("CUA_STALE_OBSERVATION", "no Armed observation for this response/window"));
        std::string errorCode;
        std::string errorMessage;
        if (!prepareInput(action, args, it->second.m_rawId, m_observation, prepared,
                          errorCode, errorMessage)) {
            return notReady(fail(std::move(errorCode), std::move(errorMessage)));
        }
        generation = m_generation;
        raw = it->second;
        request.m_windowToken = windowToken;
        request.m_title = raw.m_title;
        request.m_app = raw.m_app;
        request.m_pid = raw.m_pid;
        request.m_action = action;
        confirm = m_confirm;
    }

    struct InputConfirmPendingGuard {
        std::atomic<bool>& flag;
        explicit InputConfirmPendingGuard(std::atomic<bool>& f) : flag(f) {
            flag.store(true, std::memory_order_release);
        }
        ~InputConfirmPendingGuard() { flag.store(false, std::memory_order_release); }
    } confirmPendingGuard(m_inputConfirmPending);
    const CLFCuaConfirmDecision decision = confirm ? confirm(request) : CLFCuaConfirmDecision::Deny;
    if (decision != CLFCuaConfirmDecision::Allow) {
        const bool cancelledByUser = decision == CLFCuaConfirmDecision::Cancel;
        CLFComputerUseUiSnapshot snapshot;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            if (m_state == CLFComputerUseState::Ready && m_generation == generation &&
                m_windows.count(windowToken) != 0) {
                if (!cancelledByUser) {
                    m_deniedTokens.insert(windowToken);
                    m_deniedCount = m_deniedTokens.size();
                }
                if (m_observation.m_state == CLFComputerUseObservationState::Armed &&
                    m_observation.m_windowToken == windowToken &&
                    m_observation.m_boundResponseId == responseId) {
                    m_observation = CLFComputerUseObservation{};
                    m_observationState = CLFComputerUseObservationState::Closed;
                }
                snapshot = publishLocked();
                changed = true;
            }
        }
        if (changed) deliver(snapshot);
        if (cancelledByUser) {
            auto result = fail("CUA_CANCELLED", "confirmation cancelled by user");
            result.m_json["status"] = "cancelled";
            result.m_json["dispatched"] = false;
            result.m_json["uncertain"] = false;
            return notReady(std::move(result));
        }
        return notReady(fail("CUA_ACCESS_DENIED",
                             decision == CLFCuaConfirmDecision::Timeout ? "confirmation timed out"
                                                                       : "confirmation denied"));
    }

    CLFComputerUseUiSnapshot closedSnapshot;
    {
        std::lock_guard<std::mutex> lock(m_mu);
        if (m_state == CLFComputerUseState::Disabled)
            return notReady(fail("CUA_DISABLED", "computer use was turned off during confirmation"));
        if (m_state != CLFComputerUseState::Ready)
            return notReady(fail("CUA_NOT_READY", "computer use is not ready"));
        if (m_generation != generation)
            return notReady(fail("CUA_NOT_READY", "generation changed during confirmation"));
        if (!m_masterEnabled) return notReady(fail("CUA_DISABLED", "computer_use.enabled is false"));
        if (!m_modelVisionCapable)
            return notReady(fail("CUA_MODEL_UNSUPPORTED", "current model is not vision capable"));
        if (!m_visionEnabled)
            return notReady(fail("CUA_VISION_OFF", "image input is off; run /vision on first"));
        const auto it = m_windows.find(windowToken);
        if (it == m_windows.end())
            return notReady(fail("CUA_WINDOW_INVALID", "window listing changed during confirmation"));
        if (m_deniedTokens.count(windowToken) != 0)
            return notReady(fail("CUA_ACCESS_DENIED", "confirmation was denied for this window token"));
        if (m_observation.m_state != CLFComputerUseObservationState::Armed ||
            m_observation.m_windowToken != windowToken ||
            m_observation.m_boundResponseId != responseId)
            return notReady(fail("CUA_STALE_OBSERVATION", "observation changed during confirmation"));
        // prepare 期通过确认即立即 Close 观察（本次确认只消费一次）；run 期只剩 backend dispatch。
        m_observation = CLFComputerUseObservation{};
        m_observationState = CLFComputerUseObservationState::Closed;
        closedSnapshot = publishLocked();
    }
    deliver(closedSnapshot);

    auto impl = std::make_shared<CLFComputerUseAttempt::Impl>();
    impl->m_cancelResult.m_ok = false;
    impl->m_cancelResult.m_errorCode = "CUA_CANCELLED";
    impl->m_cancelResult.m_message = "cancelled before dispatch";
    impl->m_cancelResult.m_json = {{"cua", true}, {"status", "cancelled"}, {"dispatched", false},
                                   {"uncertain", false}, {"error_code", "CUA_CANCELLED"},
                                   {"action", action}, {"window_id", windowToken}};
    impl->m_pendingCancelResult.m_ok = false;
    impl->m_pendingCancelResult.m_errorCode = "CUA_CANCELLED";
    impl->m_pendingCancelResult.m_message = "cancellation requested while in flight";
    impl->m_pendingCancelResult.m_json = {{"cua", true}, {"status", "uncertain"}, {"dispatched", nullptr},
                                          {"uncertain", true}, {"error_code", "CUA_CANCELLED"},
                                          {"action", action}, {"window_id", windowToken}};
    impl->m_run = [this, prepared, action, windowToken, generation]() -> CLFComputerUseToolResult {
        CLF::CLFCua::CLFCuaCallResult reply;
        {
            std::lock_guard<std::mutex> callLock(m_callMu);
            try {
                reply = m_backend ? m_backend->call(prepared.m_method, prepared.m_params)
                                  : CLF::CLFCua::CLFCuaCallResult{};
            } catch (...) {
                reply = CLF::CLFCua::CLFCuaCallResult{};
                reply.m_faulted = true;
                reply.m_code = "CUA_HELPER_CRASHED";
                reply.m_message = "backend input exception";
            }
        }
        if (reply.m_faulted) {
            const std::string code = reply.m_code.empty() ? "CUA_HELPER_CRASHED" : reply.m_code;
            CLFComputerUseUiSnapshot snapshot;
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(m_mu);
                if (m_state == CLFComputerUseState::Ready && m_generation == generation) {
                    m_state = CLFComputerUseState::Faulted;
                    m_reasonCode = code;
                    m_reasonMessage = reply.m_message;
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
        if (reply.m_ok) return mapInputSuccess(action, windowToken);
        return mapInputFailure(action, windowToken, reply);
    };
    const auto backend = m_backend;
    impl->m_cancelBackend = [backend]() {
        if (backend) (void)backend->cancelActive();
    };
    return std::shared_ptr<CLFComputerUseAttempt>(new CLFComputerUseAttempt(impl));
}

CLFComputerUseToolResult CLFComputerUseManager::input(const std::string& action,
                                                       const std::string& windowToken,
                                                       const nlohmann::json& args,
                                                       std::uint64_t responseId) {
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
    PreparedInput prepared;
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
        if (responseId == 0 || m_observation.m_state != CLFComputerUseObservationState::Armed ||
            m_observation.m_windowToken != windowToken || m_observation.m_boundResponseId != responseId)
            return fail("CUA_STALE_OBSERVATION", "no Armed observation for this response/window");
        std::string errorCode;
        std::string errorMessage;
        if (!prepareInput(action, args, it->second.m_rawId, m_observation, prepared,
                          errorCode, errorMessage)) {
            return fail(std::move(errorCode), std::move(errorMessage));
        }
        generation = m_generation;
        raw = it->second;
        request.m_windowToken = windowToken;
        request.m_title = raw.m_title;
        request.m_app = raw.m_app;
        request.m_pid = raw.m_pid;
        request.m_action = action;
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
                if (m_observation.m_state == CLFComputerUseObservationState::Armed &&
                    m_observation.m_windowToken == windowToken &&
                    m_observation.m_boundResponseId == responseId) {
                    m_observation = CLFComputerUseObservation{};
                    m_observationState = CLFComputerUseObservationState::Closed;
                }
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
        if (m_deniedTokens.count(windowToken) != 0)
            return fail("CUA_ACCESS_DENIED", "confirmation was denied for this window token");
        if (m_observation.m_state != CLFComputerUseObservationState::Armed ||
            m_observation.m_windowToken != windowToken ||
            m_observation.m_boundResponseId != responseId)
            return fail("CUA_STALE_OBSERVATION", "observation changed during confirmation");
        // 通过确认即立即 Close 活动观察（无论后端随后成功/失败/取消），本次确认只消费一次。
        m_observation = CLFComputerUseObservation{};
        m_observationState = CLFComputerUseObservationState::Closed;
        closedSnapshot = publishLocked();
    }
    deliver(closedSnapshot);

    CLF::CLFCua::CLFCuaCallResult reply;
    {
        std::lock_guard<std::mutex> callLock(m_callMu);
        try {
            reply = m_backend ? m_backend->call(prepared.m_method, prepared.m_params)
                              : CLF::CLFCua::CLFCuaCallResult{};
        } catch (...) {
            reply = CLF::CLFCua::CLFCuaCallResult{};
            reply.m_faulted = true;
            reply.m_code = "CUA_HELPER_CRASHED";
            reply.m_message = "backend input exception";
        }
    }
    if (reply.m_faulted) {
        const std::string code = reply.m_code.empty() ? "CUA_HELPER_CRASHED" : reply.m_code;
        CLFComputerUseUiSnapshot snapshot;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(m_mu);
            if (m_state == CLFComputerUseState::Ready && m_generation == generation) {
                m_state = CLFComputerUseState::Faulted;
                m_reasonCode = code;
                m_reasonMessage = reply.m_message;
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
    if (reply.m_ok) return mapInputSuccess(action, windowToken);
    return mapInputFailure(action, windowToken, reply);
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
