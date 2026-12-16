// CLFAsyncSubmit.cpp — 异步提交线程管理实现

#include "CLFTUI/CLFAsyncSubmit.hpp"
#include "CLFCore/CLFLogger.hpp"

namespace CLF::CLFTUI {

CLFAsyncSubmit::~CLFAsyncSubmit() {
    join();
}

void CLFAsyncSubmit::launch(std::function<void()> task) {
    join();  // 保证上一个已完成
    m_submitting = true;
    m_thread = std::thread([this, t = std::move(task)]() {
        try {
            t();
        } catch (const std::exception& e) {
            CLF::CLFCore::CLFLogger::instance().error(
                std::string("[AsyncSubmit] Uncaught std::exception: ") + e.what());
        } catch (...) {
            CLF::CLFCore::CLFLogger::instance().error(
                "[AsyncSubmit] Uncaught unknown exception — thread rescued from std::terminate");
        }
        m_submitting = false;
        std::function<void()> onIdle;
        {
            std::lock_guard<std::mutex> lk(m_callbackMutex);
            onIdle = m_onIdle;
        }
        if (onIdle) {
            try { onIdle(); } catch (...) {}
        }
    });
}

void CLFAsyncSubmit::setOnIdle(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(m_callbackMutex);
    m_onIdle = std::move(cb);
}

void CLFAsyncSubmit::join() {
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

} // namespace CLF::CLFTUI
