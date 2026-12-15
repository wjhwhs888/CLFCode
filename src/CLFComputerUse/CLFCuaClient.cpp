// CLFCuaClient.cpp — pending 表 + 独立读线程/条件队列 CLFCuaClient（C-low）
// 读线程只负责阻塞读帧并按 id 分派；execute/cancel 用调用方互斥量 + 注入时钟等待。
// 超时：本地合成 CUA_TIMEOUT（输入 dispatched=null, uncertain=true）→ 标记 tombstone
// 并发送独立 cancel；迟到目标终态只吸收计数；grace 用尽由 monitor 线程强杀→Faulted。

#include "CLFComputerUse/CLFCuaClient.hpp"

#include <limits>
#include <thread>
#include <utility>

namespace CLF::CLFCua {

// ---------------------------------------------------------------------------
// CLFCuaPendingTable（纯状态机，既有测试保持）
// ---------------------------------------------------------------------------

std::uint64_t CLFCuaPendingTable::allocateId() { return m_nextId++; }

bool CLFCuaPendingTable::openOrdinary(std::uint64_t id) {
    if (m_entries.count(id) != 0) return false;
    m_entries.emplace(id, Entry{Kind::Ordinary, State::Active, 0});
    return true;
}

bool CLFCuaPendingTable::openCancel(std::uint64_t id, std::uint64_t targetId) {
    if (m_entries.count(id) != 0) return false;
    auto target = m_entries.find(targetId);
    if (target == m_entries.end()) return false;
    // 父本地超时后目标已是 tombstone，但仍须允许发 cancel 等迟到终态回收。
    if (target->second.m_kind != Kind::Ordinary ||
        (target->second.m_state != State::Active && target->second.m_state != State::Tombstone))
        return false;
    m_entries.emplace(id, Entry{Kind::Cancel, State::Active, targetId});
    return true;
}

CLFCuaDelivery CLFCuaPendingTable::terminalResponse(std::uint64_t id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end()) return CLFCuaDelivery::UnknownId;
    Entry& entry = it->second;
    if (entry.m_state == State::Settled) return CLFCuaDelivery::DuplicateActiveTerminal;
    if (entry.m_state == State::Tombstone) {
        ++m_lateAbsorbed;
        return CLFCuaDelivery::TombstoneAbsorbed;
    }
    entry.m_state = State::Settled;
    return entry.m_kind == Kind::Cancel ? CLFCuaDelivery::CancelAck : CLFCuaDelivery::Delivered;
}

bool CLFCuaPendingTable::markTimedOut(std::uint64_t id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || it->second.m_state != State::Active) return false;
    it->second.m_state = State::Tombstone;
    return true;
}

bool CLFCuaPendingTable::isActive(std::uint64_t id) const {
    auto it = m_entries.find(id);
    return it != m_entries.end() && it->second.m_state == State::Active;
}

bool CLFCuaPendingTable::isTombstone(std::uint64_t id) const {
    auto it = m_entries.find(id);
    return it != m_entries.end() && it->second.m_state == State::Tombstone;
}

std::size_t CLFCuaPendingTable::activeOrdinaryCount() const {
    std::size_t count = 0;
    for (const auto& [id, entry] : m_entries) {
        (void)id;
        if (entry.m_state == State::Active && entry.m_kind == Kind::Ordinary) ++count;
    }
    return count;
}

std::size_t CLFCuaPendingTable::activeCancelCount() const {
    std::size_t count = 0;
    for (const auto& [id, entry] : m_entries) {
        (void)id;
        if (entry.m_state == State::Active && entry.m_kind == Kind::Cancel) ++count;
    }
    return count;
}

namespace {

constexpr std::uint64_t kMaxTime = (std::numeric_limits<std::uint64_t>::max)();

std::uint64_t addSaturated(std::uint64_t base, std::uint64_t delta) {
    if (delta > kMaxTime - base) return kMaxTime;
    return base + delta;
}

bool isInputMethod(CLFCuaMethod method) {
    return method == CLFCuaMethod::Click || method == CLFCuaMethod::Scroll ||
           method == CLFCuaMethod::TypeText || method == CLFCuaMethod::PressKey;
}

bool isExecutableOrdinary(CLFCuaMethod method) {
    return method == CLFCuaMethod::ListWindows || method == CLFCuaMethod::Screenshot ||
           isInputMethod(method);
}

std::size_t countUtf8CodePoints(const std::string& text) {
    std::size_t count = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0u) != 0x80u) ++count;
    }
    return count;
}

void fillFromFrame(CLFCuaCallResult& out, const CLFCuaFrame& frame) {
    out.m_fromHelper = true;
    out.m_frame = frame;
    out.m_id = frame.m_id;
    out.m_timedOut = false;
    if (frame.m_ok) {
        out.m_ok = true;
        out.m_code.clear();
        out.m_message.clear();
        out.m_dispatched.reset();
        out.m_uncertain = false;
        out.m_sentUtf16Units.reset();
    } else {
        out.m_ok = false;
        out.m_code = frame.m_error.m_code;
        out.m_message = frame.m_error.m_message;
        out.m_dispatched = frame.m_error.m_dispatched;
        out.m_uncertain = frame.m_error.m_uncertain;
        out.m_sentUtf16Units = frame.m_error.m_sentUtf16Units;
    }
}

void fillCancelFromFrame(CLFCuaCancelResult& out, const CLFCuaFrame& frame) {
    out.m_received = true;
    out.m_id = frame.m_id;
    out.m_ok = frame.m_ok;
    out.m_accepted = false;
    out.m_reason.clear();
    out.m_code.clear();
    out.m_message.clear();
    if (frame.m_ok) {
        if (frame.m_result.contains("accepted") && frame.m_result["accepted"].is_boolean())
            out.m_accepted = frame.m_result["accepted"].get<bool>();
        if (frame.m_result.contains("reason") && frame.m_result["reason"].is_string())
            out.m_reason = frame.m_result["reason"].get<std::string>();
    } else {
        out.m_code = frame.m_error.m_code;
        out.m_message = frame.m_error.m_message;
        out.m_reason = frame.m_error.m_code;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// CLFCuaClient::Impl
// ---------------------------------------------------------------------------

struct CLFCuaClient::Impl {
    enum class Kind { Ordinary, Cancel };
    enum class EntryState { Active, Settled, Tombstone, Faulted };
    struct Entry {
        Kind m_kind = Kind::Ordinary;
        EntryState m_state = EntryState::Active;
        std::uint64_t m_targetId = 0;
        std::uint64_t m_deadlineMs = 0; // cancel ack 截止（普通项不用）
        CLFCuaFrame m_response{};
    };
    enum class EnsureCancel { Skipped, Existing, Issued, FailedFaulted };

    std::unique_ptr<ICLFCuaProcessFactory> m_factory;
    std::shared_ptr<ICLFCuaClock> m_clock;

    mutable std::mutex m_mu;          // 保护全部状态/时钟等待
    std::mutex m_writeMu;             // 写顺序：先 request 后 cancel；加锁顺序 writeMu→mu
    std::mutex m_lifecycleMu;         // start/shutdown 串行化

    CLFCuaClientState m_state = CLFCuaClientState::Stopped;
    std::string m_faultCode;
    std::string m_faultReason;
    std::string m_helperVersion;
    bool m_sessionLocked = false;
    std::uint64_t m_generation = 0;
    std::uint64_t m_nextId = 0;
    std::uint64_t m_lastId = 0;

    std::shared_ptr<ICLFCuaTransport> m_transport;
    std::thread m_reader;
    std::thread m_monitor;
    bool m_monitorStop = false;
    bool m_readerExited = false;
    bool m_expectEof = false;

    std::map<std::uint64_t, Entry> m_pending;
    std::map<std::uint64_t, std::uint64_t> m_cancelIdByTarget;
    std::uint64_t m_outstandingOrdinaryId = 0; // active 或 tombstone 等迟到终态
    bool m_graceActive = false;
    std::uint64_t m_graceTargetId = 0;
    std::uint64_t m_graceDeadline = 0;
    std::size_t m_lateAbsorbed = 0;
    std::size_t m_lateSuccessful = 0;

    Impl(std::unique_ptr<ICLFCuaProcessFactory> factory, std::shared_ptr<ICLFCuaClock> clock)
        : m_factory(std::move(factory)), m_clock(std::move(clock)) {}
    ~Impl() { hardStop(); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    // 调用方持 m_mu。Faulted 时把活动项标为 Faulted，唤醒所有等待者。
    bool faultLocked(const std::string& code, const std::string& reason) {
        if (m_state == CLFCuaClientState::Faulted) return false;
        m_state = CLFCuaClientState::Faulted;
        m_faultCode = code;
        m_faultReason = reason;
        m_outstandingOrdinaryId = 0;
        m_graceActive = false;
        m_graceTargetId = 0;
        m_graceDeadline = 0;
        for (auto& [id, entry] : m_pending) {
            (void)id;
            if (entry.m_state == EntryState::Active) entry.m_state = EntryState::Faulted;
        }
        m_clock->notifyAll();
        return true;
    }

    void copyFaultOutcomeLocked(CLFCuaCallResult& out, std::uint64_t id, bool input) const {
        out = CLFCuaCallResult{};
        out.m_id = id;
        out.m_faulted = true;
        out.m_fromHelper = false;
        out.m_code = m_faultCode.empty() ? "CUA_HELPER_CRASHED" : m_faultCode;
        out.m_message = m_faultReason;
        out.m_dispatched.reset();
        out.m_uncertain = input;
        out.m_timedOut = (m_faultCode == "CUA_TIMEOUT");
    }

    // ---------- 读线程 ----------
    void readerLoop(std::shared_ptr<ICLFCuaTransport> tp) {
        bool terminateNow = false;
        for (;;) {
            CLFCuaFrame frame;
            std::string readError;
            const CLFCuaReadStatus st = tp->readFrame(frame, readError);
            bool leave = false;
            {
                std::lock_guard<std::mutex> guard(m_mu);
                if (st == CLFCuaReadStatus::Frame) {
                    if (!frame.m_isResponse) {
                        if (m_state != CLFCuaClientState::Faulted)
                            faultLocked("CUA_PROTOCOL_ERROR", "protocol: helper sent non-response frame");
                        terminateNow = true;
                        leave = true;
                    } else {
                        auto it = m_pending.find(frame.m_id);
                        if (it == m_pending.end()) {
                            if (m_state != CLFCuaClientState::Faulted)
                                faultLocked("CUA_PROTOCOL_ERROR", "protocol: response for unknown id");
                            terminateNow = true;
                            leave = true;
                        } else {
                            Entry& entry = it->second;
                            if (entry.m_state == EntryState::Tombstone) {
                                ++m_lateAbsorbed;
                                if (entry.m_kind == Kind::Ordinary) {
                                    if (frame.m_ok) ++m_lateSuccessful;
                                    if (m_outstandingOrdinaryId == frame.m_id) m_outstandingOrdinaryId = 0;
                                    if (m_graceActive && m_graceTargetId == frame.m_id) m_graceActive = false;
                                }
                                m_clock->notifyAll();
                            } else if (entry.m_state == EntryState::Active) {
                                entry.m_state = EntryState::Settled;
                                entry.m_response = frame;
                                if (entry.m_kind == Kind::Ordinary) {
                                    if (m_outstandingOrdinaryId == frame.m_id) m_outstandingOrdinaryId = 0;
                                    if (m_graceActive && m_graceTargetId == frame.m_id) m_graceActive = false;
                                }
                                m_clock->notifyAll();
                            } else {
                                // 已结算/已失效 id 的重复终态：协议错（Faulted 保持首因）。
                                if (m_state != CLFCuaClientState::Faulted) {
                                    faultLocked("CUA_PROTOCOL_ERROR", "protocol: duplicate terminal response");
                                    terminateNow = true;
                                }
                                leave = true;
                            }
                        }
                    }
                } else {
                    m_readerExited = true;
                    if (!m_expectEof && m_state != CLFCuaClientState::Faulted) {
                        const bool protocol = (st == CLFCuaReadStatus::ProtocolError);
                        std::string reason;
                        if (protocol) reason = readError.empty() ? "protocol: invalid helper frame" : readError;
                        else if (st == CLFCuaReadStatus::Eof) reason = "helper EOF";
                        else reason = readError.empty() ? "helper transport error" : readError;
                        faultLocked(protocol ? "CUA_PROTOCOL_ERROR" : "CUA_HELPER_CRASHED", reason);
                        terminateNow = true;
                    }
                    m_clock->notifyAll();
                    leave = true;
                }
            }
            if (leave) break;
        }
        {
            std::lock_guard<std::mutex> guard(m_mu);
            m_readerExited = true;
            m_clock->notifyAll();
        }
        if (terminateNow) tp->terminate();
    }

    // ---------- grace 监控线程（只由注入时钟驱动） ----------
    void monitorLoop() {
        std::unique_lock<std::mutex> lk(m_mu);
        for (;;) {
            if (m_monitorStop) break;
            if (!m_graceActive) {
                m_clock->wait(lk, kMaxTime);
                continue;
            }
            const std::uint64_t now = m_clock->nowMs();
            if (now >= m_graceDeadline) {
                if (m_outstandingOrdinaryId == m_graceTargetId &&
                    m_state != CLFCuaClientState::Faulted && m_state != CLFCuaClientState::Stopped) {
                    faultLocked("CUA_TIMEOUT", "cancel grace expired before target terminal");
                    auto tp = m_transport;
                    lk.unlock();
                    if (tp) tp->terminate();
                    lk.lock();
                    continue;
                }
                m_graceActive = false;
                m_clock->notifyAll();
                continue;
            }
            m_clock->wait(lk, m_graceDeadline);
        }
    }

    EnsureCancel ensureCancelForTarget(std::uint64_t target, std::uint64_t& cancelId, std::string& error) {
        cancelId = 0;
        error.clear();
        std::unique_lock<std::mutex> wl(m_writeMu);
        std::unique_lock<std::mutex> lk(m_mu);
        auto existing = m_cancelIdByTarget.find(target);
        if (existing != m_cancelIdByTarget.end()) {
            cancelId = existing->second;
            return EnsureCancel::Existing;
        }
        if (m_state == CLFCuaClientState::Faulted || m_state == CLFCuaClientState::Stopped ||
            m_state == CLFCuaClientState::Starting) {
            error = m_faultReason;
            return EnsureCancel::Skipped;
        }
        if (m_outstandingOrdinaryId != target) return EnsureCancel::Skipped;

        const std::uint64_t now = m_clock->nowMs();
        const std::uint64_t cid = ++m_nextId;
        Entry cancelEntry;
        cancelEntry.m_kind = Kind::Cancel;
        cancelEntry.m_state = EntryState::Active;
        cancelEntry.m_targetId = target;
        cancelEntry.m_deadlineMs = addSaturated(now, static_cast<std::uint64_t>(cancelGraceMs()));
        m_pending.emplace(cid, cancelEntry);
        m_cancelIdByTarget.emplace(target, cid);
        m_lastId = cid;
        if (!m_graceActive) {
            m_graceActive = true;
            m_graceTargetId = target;
            m_graceDeadline = cancelEntry.m_deadlineMs;
        }
        std::vector<std::uint8_t> bytes;
        std::string encodeError;
        if (!encodeRequest(cid, CLFCuaMethod::Cancel, nlohmann::json{{"target_id", target}}, bytes, encodeError)) {
            m_pending.erase(cid);
            m_cancelIdByTarget.erase(target);
            error = encodeError;
            m_clock->notifyAll();
            return EnsureCancel::Skipped;
        }
        auto tp = m_transport;
        lk.unlock();
        std::string writeError;
        const bool wrote = tp && tp->writeFrame(bytes, writeError);
        if (!wrote) {
            lk.lock();
            faultLocked("CUA_HELPER_CRASHED", "cancel write failed: " +
                        (writeError.empty() ? std::string("not started") : writeError));
            error = m_faultReason;
            auto terminateTp = m_transport;
            lk.unlock();
            wl.unlock();
            if (terminateTp) terminateTp->terminate();
            return EnsureCancel::FailedFaulted;
        }
        lk.lock();
        m_clock->notifyAll();
        cancelId = cid;
        return EnsureCancel::Issued;
    }

    void terminateAndJoinSession(std::shared_ptr<ICLFCuaTransport> tp) {
        if (tp) tp->terminate();
        if (m_reader.joinable()) m_reader.join();
        if (m_monitor.joinable()) m_monitor.join();
        std::lock_guard<std::mutex> lk(m_mu);
        m_transport.reset();
        m_expectEof = false;
        m_graceActive = false;
        m_outstandingOrdinaryId = 0;
    }

    // ---------- start ----------
    bool start(std::string& error) {
        error.clear();
        std::lock_guard<std::mutex> life(m_lifecycleMu);
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_state != CLFCuaClientState::Stopped) {
                if (m_state == CLFCuaClientState::Faulted)
                    error = "faulted: " + m_faultReason;
                else if (m_state == CLFCuaClientState::Ready)
                    error = "already ready";
                else
                    error = "not stopped";
                return false;
            }
            if (m_reader.joinable() || m_monitor.joinable()) {
                error = "internal: previous threads not joined";
                return false;
            }
            m_state = CLFCuaClientState::Starting;
            m_faultCode.clear();
            m_faultReason.clear();
            m_helperVersion.clear();
            m_sessionLocked = false;
            m_pending.clear();
            m_cancelIdByTarget.clear();
            m_nextId = 0;
            m_lastId = 0;
            m_outstandingOrdinaryId = 0;
            m_graceActive = false;
            m_graceTargetId = 0;
            m_graceDeadline = 0;
            m_lateAbsorbed = 0;
            m_lateSuccessful = 0;
            m_readerExited = false;
            m_monitorStop = false;
            m_expectEof = false;
        }

        std::string startError;
        std::unique_ptr<ICLFCuaTransport> raw;
        if (m_factory) raw = m_factory->start(startError);
        if (!raw) {
            if (startError.empty()) startError = "helper start failed";
            std::lock_guard<std::mutex> lk(m_mu);
            m_state = CLFCuaClientState::Faulted;
            m_faultCode = "CUA_HELPER_CRASHED";
            m_faultReason = startError;
            m_clock->notifyAll();
            error = startError;
            return false;
        }
        std::shared_ptr<ICLFCuaTransport> tp(std::move(raw));
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_transport = tp;
            ++m_generation;
            m_reader = std::thread([this, tp] { readerLoop(tp); });
            m_monitor = std::thread([this] { monitorLoop(); });
            m_clock->notifyAll();
        }

        CLFCuaCallResult hello = executeInternal(CLFCuaMethod::Hello, nlohmann::json::object(),
                                                 kHelloTimeoutMs, true);
        bool ok = false;
        std::string failure;
        if (hello.m_fromHelper && hello.m_frame.m_ok) {
            std::string validationError;
            if (validateHelloResult(hello.m_frame.m_result, validationError)) {
                std::lock_guard<std::mutex> lk(m_mu);
                if (m_state == CLFCuaClientState::Starting) {
                    m_helperVersion = hello.m_frame.m_result["helperVersion"].get<std::string>();
                    m_sessionLocked = hello.m_frame.m_result["session_locked"].get<bool>();
                    m_state = CLFCuaClientState::Ready;
                    m_clock->notifyAll();
                    ok = true;
                } else {
                    failure = m_faultReason.empty() ? "faulted during hello" : m_faultReason;
                }
            } else {
                failure = "hello: " + validationError;
            }
        } else if (hello.m_fromHelper) {
            failure = "hello error: " + hello.m_frame.m_error.m_code;
        } else {
            failure = hello.m_message.empty() ? hello.m_code : hello.m_message;
        }
        if (ok) return true;

        std::string finalReason;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_state != CLFCuaClientState::Faulted) {
                std::string code = hello.m_timedOut ? "CUA_TIMEOUT"
                                 : (hello.m_fromHelper ? "CUA_PROTOCOL_ERROR" : hello.m_code);
                if (code.empty()) code = "CUA_HELPER_CRASHED";
                faultLocked(code, failure.empty() ? "hello failed" : failure);
            }
            finalReason = m_faultReason;
            m_monitorStop = true;
            m_clock->notifyAll();
        }
        tp->terminate();
        if (m_reader.joinable()) m_reader.join();
        if (m_monitor.joinable()) m_monitor.join();
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_transport.reset();
            m_expectEof = false;
        }
        error = finalReason.empty() ? "hello failed" : finalReason;
        return false;
    }

    // ---------- execute ----------
    CLFCuaCallResult executeInternal(CLFCuaMethod method, const nlohmann::json& params,
                                     int timeoutMs, bool helloMode) {
        CLFCuaCallResult out;
        const bool input = isInputMethod(method);
        if (!helloMode && !isExecutableOrdinary(method)) {
            out.m_code = "CUA_NOT_READY";
            out.m_message = "method not allowed through ordinary execute";
            return out;
        }
        if (timeoutMs < 0) timeoutMs = CLFCuaClient::defaultTimeoutMs(method, params);
        if (timeoutMs < 0) timeoutMs = 0;

        std::unique_lock<std::mutex> writeLock(m_writeMu);
        std::uint64_t id = 0;
        std::shared_ptr<ICLFCuaTransport> tp;
        std::vector<std::uint8_t> bytes;
        std::uint64_t deadline = 0;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (helloMode) {
                if (m_state != CLFCuaClientState::Starting || m_outstandingOrdinaryId != 0) {
                    out.m_code = "CUA_NOT_READY";
                    out.m_message = "hello not allowed in current state";
                    return out;
                }
            } else {
                if (m_state != CLFCuaClientState::Ready) {
                    out.m_faulted = (m_state == CLFCuaClientState::Faulted);
                    out.m_code = "CUA_NOT_READY";
                    out.m_message = out.m_faulted && !m_faultReason.empty()
                        ? ("not ready: " + m_faultReason) : "not ready";
                    if (input) out.m_dispatched = false;
                    return out;
                }
                if (m_outstandingOrdinaryId != 0) {
                    out.m_code = "CUA_BUSY";
                    out.m_message = "another ordinary request is in flight";
                    if (input) out.m_dispatched = false;
                    out.m_uncertain = false;
                    return out;
                }
            }
            id = ++m_nextId;
            std::string encodeError;
            if (!encodeRequest(id, method, params, bytes, encodeError)) {
                out.m_id = id;
                out.m_code = input ? "CUA_INPUT_UNSUPPORTED" : "CUA_PROTOCOL_ERROR";
                out.m_message = encodeError;
                if (input) out.m_dispatched = false;
                return out;
            }
            Entry entry;
            entry.m_kind = Kind::Ordinary;
            entry.m_state = EntryState::Active;
            m_pending.emplace(id, std::move(entry));
            m_outstandingOrdinaryId = id;
            m_lastId = id;
            // 超时预算从请求发起（写出前）计起，不能把写帧调度延迟算进合法等待上限。
            deadline = addSaturated(m_clock->nowMs(), static_cast<std::uint64_t>(timeoutMs));
            tp = m_transport;
        }
        std::string writeError;
        const bool wrote = tp && tp->writeFrame(bytes, writeError);
        if (!wrote) {
            std::shared_ptr<ICLFCuaTransport> terminateTp;
            {
                std::lock_guard<std::mutex> lk(m_mu);
                if (m_state != CLFCuaClientState::Faulted)
                    faultLocked("CUA_HELPER_CRASHED", "write failed: " +
                                (writeError.empty() ? std::string("not started") : writeError));
                terminateTp = m_transport;
                copyFaultOutcomeLocked(out, id, input);
            }
            writeLock.unlock();
            if (terminateTp) terminateTp->terminate();
            return out;
        }
        writeLock.unlock();

        std::unique_lock<std::mutex> lk(m_mu);
        for (;;) {
            auto it = m_pending.find(id);
            if (it == m_pending.end()) {
                out.m_id = id;
                out.m_code = "CUA_PROTOCOL_ERROR";
                out.m_message = "internal: pending entry lost";
                return out;
            }
            Entry& entry = it->second;
            if (entry.m_state == EntryState::Settled) {
                CLFCuaFrame frame = entry.m_response;
                lk.unlock();
                fillFromFrame(out, frame);
                return out;
            }
            if (m_state == CLFCuaClientState::Faulted || entry.m_state == EntryState::Faulted) {
                copyFaultOutcomeLocked(out, id, input);
                return out;
            }
            const std::uint64_t now = m_clock->nowMs();
            if (now >= deadline) {
                if (helloMode) {
                    entry.m_state = EntryState::Faulted;
                    faultLocked("CUA_TIMEOUT", "hello timeout");
                    auto terminateTp = m_transport;
                    copyFaultOutcomeLocked(out, id, input);
                    lk.unlock();
                    if (terminateTp) terminateTp->terminate();
                    return out;
                }
                entry.m_state = EntryState::Tombstone;
                if (!m_graceActive) {
                    m_graceActive = true;
                    m_graceTargetId = id;
                    m_graceDeadline = addSaturated(now, static_cast<std::uint64_t>(cancelGraceMs()));
                }
                const bool graceExpired = (now >= m_graceDeadline);
                std::shared_ptr<ICLFCuaTransport> terminateTp;
                if (graceExpired) {
                    faultLocked("CUA_TIMEOUT", "cancel grace expired before target terminal");
                    terminateTp = m_transport;
                }
                m_clock->notifyAll();
                lk.unlock();
                out.m_ok = false;
                out.m_fromHelper = false;
                out.m_id = id;
                out.m_code = "CUA_TIMEOUT";
                out.m_message = "host deadline reached (" + std::to_string(timeoutMs) + " ms)";
                out.m_dispatched.reset();
                out.m_uncertain = input;
                out.m_timedOut = true;
                if (terminateTp) terminateTp->terminate();
                else {
                    std::uint64_t cancelId = 0;
                    std::string ensureError;
                    (void)ensureCancelForTarget(id, cancelId, ensureError);
                }
                std::lock_guard<std::mutex> chk(m_mu);
                out.m_faulted = (m_state == CLFCuaClientState::Faulted);
                if (out.m_faulted) out.m_code = m_faultCode;
                return out;
            }
            m_clock->wait(lk, deadline);
        }
    }

    CLFCuaCallResult execute(CLFCuaMethod method, const nlohmann::json& params, int timeoutMs) {
        return executeInternal(method, params, timeoutMs, false);
    }

    // ---------- cancelActive ----------
    CLFCuaCancelResult cancelActive() {
        CLFCuaCancelResult out;
        std::uint64_t target = 0;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_state == CLFCuaClientState::Faulted) {
                out.m_faulted = true;
                out.m_code = m_faultCode;
                out.m_message = m_faultReason;
                return out;
            }
            if (m_state != CLFCuaClientState::Ready) {
                out.m_code = "CUA_NOT_READY";
                out.m_message = "not ready";
                return out;
            }
            if (m_outstandingOrdinaryId == 0) {
                out.m_code = "CUA_NOT_READY";
                out.m_message = "no active ordinary request";
                return out;
            }
            target = m_outstandingOrdinaryId;
        }
        out.m_targetId = target;
        std::uint64_t cancelId = 0;
        std::string ensureError;
        const EnsureCancel st = ensureCancelForTarget(target, cancelId, ensureError);
        if (st == EnsureCancel::FailedFaulted) {
            std::lock_guard<std::mutex> lk(m_mu);
            out.m_faulted = true;
            out.m_code = m_faultCode;
            out.m_message = m_faultReason;
            return out;
        }
        if (cancelId == 0) {
            std::lock_guard<std::mutex> lk(m_mu);
            out.m_faulted = (m_state == CLFCuaClientState::Faulted);
            if (out.m_faulted) {
                out.m_code = m_faultCode;
                out.m_message = m_faultReason;
            } else {
                out.m_code = "CUA_NOT_READY";
                out.m_message = ensureError.empty() ? "no active ordinary request" : ensureError;
            }
            return out;
        }
        out.m_id = cancelId;
        std::unique_lock<std::mutex> lk(m_mu);
        std::uint64_t ackDeadline = 0;
        auto cit = m_pending.find(cancelId);
        if (cit != m_pending.end()) ackDeadline = cit->second.m_deadlineMs;
        if (ackDeadline == 0)
            ackDeadline = addSaturated(m_clock->nowMs(), static_cast<std::uint64_t>(cancelGraceMs()));
        for (;;) {
            cit = m_pending.find(cancelId);
            if (cit != m_pending.end() && cit->second.m_state == EntryState::Settled) {
                CLFCuaFrame frame = cit->second.m_response;
                lk.unlock();
                fillCancelFromFrame(out, frame);
                return out;
            }
            if (m_state == CLFCuaClientState::Faulted) {
                out.m_faulted = true;
                out.m_code = m_faultCode;
                out.m_message = m_faultReason;
                return out;
            }
            const std::uint64_t now = m_clock->nowMs();
            if (now >= ackDeadline) {
                std::shared_ptr<ICLFCuaTransport> terminateTp;
                if (m_outstandingOrdinaryId == target && m_graceActive && now >= m_graceDeadline &&
                    m_state != CLFCuaClientState::Faulted) {
                    faultLocked("CUA_TIMEOUT", "cancel ack and target terminal timed out");
                    terminateTp = m_transport;
                }
                out.m_received = false;
                out.m_faulted = (m_state == CLFCuaClientState::Faulted);
                if (out.m_faulted) {
                    out.m_code = m_faultCode;
                    out.m_message = m_faultReason;
                    lk.unlock();
                    if (terminateTp) terminateTp->terminate();
                    return out;
                }
                out.m_code = "CUA_TIMEOUT";
                out.m_message = "cancel ack timeout";
                return out;
            }
            std::uint64_t wakeAt = ackDeadline;
            if (m_outstandingOrdinaryId == target && m_graceActive && m_graceDeadline < wakeAt)
                wakeAt = m_graceDeadline;
            m_clock->wait(lk, wakeAt);
        }
    }

    // ---------- shutdown ----------
    bool cleanupFaultedToStopped(std::string* errorOut) {
        std::shared_ptr<ICLFCuaTransport> tp;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_monitorStop = true;
            m_expectEof = true;
            tp = m_transport;
            m_clock->notifyAll();
        }
        if (tp) tp->terminate();
        if (m_reader.joinable()) m_reader.join();
        if (m_monitor.joinable()) m_monitor.join();
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_transport.reset();
            m_expectEof = false;
            m_state = CLFCuaClientState::Stopped;
            m_clock->notifyAll();
        }
        if (errorOut) errorOut->clear();
        return true;
    }

    bool shutdown(std::string& error) {
        error.clear();
        std::lock_guard<std::mutex> life(m_lifecycleMu);
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_state == CLFCuaClientState::Stopped) return true;
            if (m_state == CLFCuaClientState::Starting) {
                error = "not ready";
                return false;
            }
            if (m_state == CLFCuaClientState::Faulted) {
                // 故障清理（Job 终止/线程 join）完成后可回到 Stopped 以便显式重启。
                // 释放锁后调用 cleanup。
            }
        }
        bool isFaulted = false;
        bool needCancel = false;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            isFaulted = (m_state == CLFCuaClientState::Faulted);
            needCancel = (m_state == CLFCuaClientState::Ready && m_outstandingOrdinaryId != 0);
        }
        if (isFaulted) return cleanupFaultedToStopped(&error);

        if (needCancel) {
            (void)cancelActive();
            std::unique_lock<std::mutex> lk(m_mu);
            for (;;) {
                if (m_state == CLFCuaClientState::Faulted) break;
                if (m_outstandingOrdinaryId == 0) break;
                const std::uint64_t now = m_clock->nowMs();
                if (m_graceActive && now >= m_graceDeadline) {
                    faultLocked("CUA_TIMEOUT", "cancel grace expired during shutdown");
                    auto tp = m_transport;
                    lk.unlock();
                    if (tp) tp->terminate();
                    lk.lock();
                    break;
                }
                const std::uint64_t wakeAt = m_graceActive
                    ? m_graceDeadline
                    : addSaturated(now, static_cast<std::uint64_t>(cancelGraceMs()));
                m_clock->wait(lk, wakeAt);
            }
            if (m_state == CLFCuaClientState::Faulted) {
                error = m_faultReason;
                lk.unlock();
                std::string cleanupError;
                (void)cleanupFaultedToStopped(&cleanupError);
                return false;
            }
        }

        std::unique_lock<std::mutex> writeLock(m_writeMu);
        std::unique_lock<std::mutex> lk(m_mu);
        if (m_state != CLFCuaClientState::Ready || m_outstandingOrdinaryId != 0) {
            error = (m_state == CLFCuaClientState::Faulted) ? m_faultReason : "not ready";
            return false;
        }
        m_state = CLFCuaClientState::Stopping;
        m_expectEof = true;
        const std::uint64_t id = ++m_nextId;
        Entry entry;
        entry.m_kind = Kind::Ordinary;
        entry.m_state = EntryState::Active;
        m_pending.emplace(id, std::move(entry));
        m_outstandingOrdinaryId = id;
        m_lastId = id;
        const std::uint64_t ackDeadline = addSaturated(
            m_clock->nowMs(), static_cast<std::uint64_t>(cancelGraceMs()));
        std::vector<std::uint8_t> bytes;
        std::string encodeError;
        if (!encodeRequest(id, CLFCuaMethod::Shutdown, nlohmann::json::object(), bytes, encodeError)) {
            faultLocked("CUA_PROTOCOL_ERROR", "shutdown encode failed: " + encodeError);
            lk.unlock();
            writeLock.unlock();
            error = m_faultReason;
            std::string cleanupError;
            (void)cleanupFaultedToStopped(&cleanupError);
            return false;
        }
        auto tp = m_transport;
        lk.unlock();
        std::string writeError;
        const bool wrote = tp && tp->writeFrame(bytes, writeError);
        writeLock.unlock();
        lk.lock();
        if (!wrote)
            faultLocked("CUA_HELPER_CRASHED", "shutdown write failed: " +
                        (writeError.empty() ? std::string("not started") : writeError));

        while (m_state != CLFCuaClientState::Faulted) {
            auto it = m_pending.find(id);
            if (it != m_pending.end() && it->second.m_state == EntryState::Settled) break;
            if (m_clock->nowMs() >= ackDeadline) {
                faultLocked("CUA_TIMEOUT", "shutdown ack timeout");
                break;
            }
            m_clock->wait(lk, ackDeadline);
        }
        bool success = false;
        if (m_state != CLFCuaClientState::Faulted) {
            auto it = m_pending.find(id);
            if (it != m_pending.end() && it->second.m_state == EntryState::Settled) {
                const CLFCuaFrame frame = it->second.m_response;
                if (!frame.m_ok) {
                    faultLocked("CUA_PROTOCOL_ERROR", "shutdown helper error: " + frame.m_error.m_code);
                } else {
                    const std::uint64_t exitDeadline = addSaturated(
                        m_clock->nowMs(), static_cast<std::uint64_t>(cancelGraceMs()));
                    while (!m_readerExited && m_state != CLFCuaClientState::Faulted) {
                        if (m_clock->nowMs() >= exitDeadline) {
                            faultLocked("CUA_TIMEOUT", "shutdown exit timeout");
                            break;
                        }
                        m_clock->wait(lk, exitDeadline);
                    }
                    if (m_readerExited && m_state != CLFCuaClientState::Faulted) success = true;
                }
            } else {
                faultLocked("CUA_PROTOCOL_ERROR", "shutdown response lost");
            }
        }
        if (success) {
            m_monitorStop = true;
            m_clock->notifyAll();
            lk.unlock();
            if (m_reader.joinable()) m_reader.join();
            if (m_monitor.joinable()) m_monitor.join();
            lk.lock();
            m_transport.reset();
            m_expectEof = false;
            m_outstandingOrdinaryId = 0;
            m_graceActive = false;
            m_state = CLFCuaClientState::Stopped;
            m_clock->notifyAll();
            return true;
        }
        error = m_faultReason.empty() ? "shutdown failed" : m_faultReason;
        m_monitorStop = true;
        m_clock->notifyAll();
        auto terminateTp = m_transport;
        lk.unlock();
        if (terminateTp) terminateTp->terminate();
        if (m_reader.joinable()) m_reader.join();
        if (m_monitor.joinable()) m_monitor.join();
        lk.lock();
        m_transport.reset();
        m_expectEof = false;
        m_clock->notifyAll();
        return false;
    }

    void hardStop() {
        std::shared_ptr<ICLFCuaTransport> tp;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_monitorStop = true;
            m_expectEof = true;
            m_graceActive = false;
            tp = m_transport;
            m_clock->notifyAll();
        }
        if (tp) tp->terminate();
        if (m_reader.joinable()) m_reader.join();
        if (m_monitor.joinable()) m_monitor.join();
        std::lock_guard<std::mutex> lk(m_mu);
        m_transport.reset();
        m_expectEof = false;
        m_state = CLFCuaClientState::Stopped;
    }
};

// ---------------------------------------------------------------------------
// 公共壳
// ---------------------------------------------------------------------------

int CLFCuaClient::defaultTimeoutMs(CLFCuaMethod method, const nlohmann::json& params) {
    switch (method) {
    case CLFCuaMethod::Hello: return kHelloTimeoutMs;
    case CLFCuaMethod::Screenshot:
    case CLFCuaMethod::ListWindows: return kScreenshotTimeoutMs;
    case CLFCuaMethod::Click: {
        bool left = true;
        int count = 1;
        if (params.is_object()) {
            if (params.contains("button") && params["button"].is_string()) {
                const std::string button = params["button"].get<std::string>();
                left = (button == "left");
            }
            if (params.contains("count") && params["count"].is_number_integer()) {
                count = params["count"].get<int>();
            }
        }
        return parentWaitMs(clickPlannedEvents(left, count));
    }
    case CLFCuaMethod::Scroll: return parentWaitMs(scrollPlannedEvents());
    case CLFCuaMethod::PressKey: return parentWaitMs(pressKeyPlannedEvents());
    case CLFCuaMethod::TypeText: {
        std::size_t chars = 0;
        if (params.is_object() && params.contains("text") && params["text"].is_string())
            chars = countUtf8CodePoints(params["text"].get<std::string>());
        return parentWaitMs(typeTextPlannedEvents(chars));
    }
    case CLFCuaMethod::Shutdown:
    case CLFCuaMethod::Cancel: return cancelGraceMs();
    }
    return -1;
}

CLFCuaClient::CLFCuaClient()
    : m_impl(std::make_unique<Impl>(makeDefaultCuaProcessFactory(), std::make_shared<CLFCuaSteadyClock>())) {}

CLFCuaClient::CLFCuaClient(std::unique_ptr<ICLFCuaProcessFactory> factory, std::shared_ptr<ICLFCuaClock> clock)
    : m_impl(std::make_unique<Impl>(std::move(factory), std::move(clock))) {
    if (!m_impl->m_clock) m_impl->m_clock = std::make_shared<CLFCuaSteadyClock>();
}

CLFCuaClient::~CLFCuaClient() = default;

bool CLFCuaClient::start(std::string& error) { return m_impl->start(error); }
CLFCuaCallResult CLFCuaClient::execute(CLFCuaMethod method, const nlohmann::json& params, int timeoutMs) {
    return m_impl->execute(method, params, timeoutMs);
}
CLFCuaCancelResult CLFCuaClient::cancelActive() { return m_impl->cancelActive(); }
bool CLFCuaClient::shutdown(std::string& error) { return m_impl->shutdown(error); }

CLFCuaClientState CLFCuaClient::state() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_state;
}
bool CLFCuaClient::ready() const { return state() == CLFCuaClientState::Ready; }
bool CLFCuaClient::faulted() const { return state() == CLFCuaClientState::Faulted; }
std::string CLFCuaClient::helperVersion() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_helperVersion;
}
bool CLFCuaClient::sessionLocked() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_sessionLocked;
}
std::uint64_t CLFCuaClient::generation() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_generation;
}
std::uint64_t CLFCuaClient::lastId() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_lastId;
}
std::size_t CLFCuaClient::lateAbsorbedCount() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_lateAbsorbed;
}
std::size_t CLFCuaClient::lateSuccessfulCount() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_lateSuccessful;
}
std::string CLFCuaClient::faultCode() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_faultCode;
}
std::string CLFCuaClient::faultReason() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_faultReason;
}
std::uint64_t CLFCuaClient::activeOrdinaryId() const {
    std::lock_guard<std::mutex> lk(m_impl->m_mu);
    return m_impl->m_outstandingOrdinaryId;
}
std::uint32_t CLFCuaClient::processId() const {
    std::shared_ptr<ICLFCuaTransport> tp;
    {
        std::lock_guard<std::mutex> lk(m_impl->m_mu);
        tp = m_impl->m_transport;
    }
    return tp ? tp->processId() : 0;
}

#ifndef _WIN32
std::unique_ptr<ICLFCuaProcessFactory> makeDefaultCuaProcessFactory() { return nullptr; }
#endif

} // namespace CLF::CLFCua
