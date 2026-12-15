// CLFCuaClock.cpp — steady/Fake 可注入时钟实现（C-low）

#include "CLFComputerUse/CLFCuaClock.hpp"

#include <chrono>
#include <limits>

namespace CLF::CLFCua {

std::uint64_t CLFCuaSteadyClock::nowMs() const {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

void CLFCuaSteadyClock::wait(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineMs) {
    const std::uint64_t now = nowMs();
    if (now >= deadlineMs) return;
    if (deadlineMs == (std::numeric_limits<std::uint64_t>::max)()) {
        m_cv.wait(lock);
        return;
    }
    const auto remaining = std::chrono::milliseconds(deadlineMs - now);
    m_cv.wait_until(lock, std::chrono::steady_clock::now() + remaining);
}

void CLFCuaSteadyClock::notifyAll() { m_cv.notify_all(); }

std::uint64_t CLFCuaFakeClock::nowMs() const {
    std::lock_guard<std::mutex> guard(m_mu);
    return m_now;
}

void CLFCuaFakeClock::wait(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineMs) {
    std::unique_lock<std::mutex> clockLock(m_mu);
    if (m_now >= deadlineMs) return;
    // 先取得时钟内部互斥量，再释放调用方互斥量并原子进入等待：advance() 必须
    // 取得 m_mu 才能推进并 notify，因此不会在“已检查时间”和“开始等待”之间丢唤醒。
    lock.unlock();
    m_cv.wait(clockLock);
    clockLock.unlock();
    lock.lock();
}

void CLFCuaFakeClock::notifyAll() {
    // 与 wait 的 m_mu 顺序一致：通知者先取得 m_mu 再通知，避免丢唤醒。
    std::lock_guard<std::mutex> guard(m_mu);
    m_cv.notify_all();
}

std::uint64_t CLFCuaFakeClock::advance(std::uint64_t deltaMs) {
    std::lock_guard<std::mutex> guard(m_mu);
    const auto max = (std::numeric_limits<std::uint64_t>::max)();
    if (deltaMs > max - m_now) m_now = max;
    else m_now += deltaMs;
    m_cv.notify_all();
    return m_now;
}

} // namespace CLF::CLFCua
