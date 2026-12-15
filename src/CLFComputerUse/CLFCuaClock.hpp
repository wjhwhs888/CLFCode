// CLFCuaClock.hpp — CUA 宿主侧可注入单调时钟（设计 v1.1 §2.2/§6.5；C-low）
// CLFCuaClient 的等待/超时/grace 只通过本接口计时；生产用 steady_clock，
// 测试用 CLFCuaFakeClock 手动 advance，不靠墙钟睡眠触发超时。
// wait(lock, deadline) 在入口持有调用方互斥量，返回时仍持有；允许虚假唤醒，
// 调用方必须循环检查谓词与 nowMs()。notifyAll() 可由任意线程调用。

#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace CLF::CLFCua {

class ICLFCuaClock {
public:
    virtual ~ICLFCuaClock() = default;
    virtual std::uint64_t nowMs() const = 0;
    virtual void wait(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineMs) = 0;
    virtual void notifyAll() = 0;
};

class CLFCuaSteadyClock final : public ICLFCuaClock {
public:
    std::uint64_t nowMs() const override;
    void wait(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineMs) override;
    void notifyAll() override;

private:
    std::condition_variable m_cv;
};

// 确定性测试时钟：初始 0ms；advance(delta) 仅由测试线程调用。
class CLFCuaFakeClock final : public ICLFCuaClock {
public:
    explicit CLFCuaFakeClock(std::uint64_t startMs = 0) : m_now(startMs) {}

    std::uint64_t nowMs() const override;
    void wait(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineMs) override;
    void notifyAll() override;
    std::uint64_t advance(std::uint64_t deltaMs);

private:
    mutable std::mutex m_mu;
    std::condition_variable m_cv;
    std::uint64_t m_now = 0;
};

} // namespace CLF::CLFCua
