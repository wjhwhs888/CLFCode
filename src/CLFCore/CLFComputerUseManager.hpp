// CLFComputerUseManager.hpp — CUA 产品会话 Manager（设计 v1.1 §2.2/§3.1/§4；C-high 切片）
// 本文件是 core 自有 C++ 接口（不跨 DLL ABI、不进入插件 API）。当前切片先落：
//   - 可注入 ICLFCuaBackend（start/shutdown）与 ICLFCuaClock（复用 CLF::CLFCua）
//   - Disabled/Starting/Ready/Stopping/Faulted 状态机、generation、快照 revision
//   - 逐次 on 前置门禁（master/视觉模型/vision/helper present）
//   - 非阻塞后台 start/shutdown；旧 generation 结果忽略；UI 快照锁外回调
// 逐次确认/窗口 token/观察 Armed/工具 authorize 在后续切片接入，本切片不声称那些用例通过。

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "CLFComputerUse/CLFCuaClock.hpp"

namespace CLF::CLFCore {

enum class CLFComputerUseState { Disabled, Starting, Ready, Stopping, Faulted };
enum class CLFComputerUseObservationState { Closed, Captured, Armed };

struct CLFCuaBackendStartResult {
    bool m_ok = false;
    std::string m_helperVersion;
    bool m_sessionLocked = false;
    std::string m_errorCode;
    std::string m_error;
};

struct CLFCuaBackendShutdownResult {
    bool m_ok = false;
    std::string m_errorCode;
    std::string m_error;
};

// 真实适配器在 C-high 后续包 CLFCuaClient（start/handshake、shutdown，再扩展 list/screenshot/input/cancel）；
// FakeBackend 可脚本化阻塞/失败/迟到结果并记录调用次数。
class ICLFCuaBackend {
public:
    virtual ~ICLFCuaBackend() = default;
    virtual CLFCuaBackendStartResult start() = 0;
    virtual CLFCuaBackendShutdownResult shutdown() = 0;
};

struct CLFComputerUseOperationResult {
    bool m_ok = false;
    std::string m_errorCode;
    std::string m_message;
};

// 只读 UI 快照：无 HWND、无正文、无路径、无授权能力；仅显示用。
struct CLFComputerUseUiSnapshot {
    CLFComputerUseState m_state = CLFComputerUseState::Disabled;
    std::uint64_t m_generation = 0;
    std::string m_reasonCode;
    CLFComputerUseObservationState m_observationState = CLFComputerUseObservationState::Closed;
    std::size_t m_deniedCount = 0;
    std::uint64_t m_revision = 0;
};

class CLFComputerUseManager {
public:
    explicit CLFComputerUseManager(std::shared_ptr<ICLFCuaBackend> backend,
                                   std::shared_ptr<CLF::CLFCua::ICLFCuaClock> clock = {});
    ~CLFComputerUseManager();
    CLFComputerUseManager(const CLFComputerUseManager&) = delete;
    CLFComputerUseManager& operator=(const CLFComputerUseManager&) = delete;

    // 会话门禁输入（master 配置/模型能力/vision 开关/helper 可执行存在）；
    // 仅在 on 时读取，非 Ready 时工具 gate 的 CUA_NOT_READY/CUA_DISABLED 等其他切片使用。
    void setMasterEnabled(bool enabled);
    void setModelVisionCapable(bool capable);
    void setVisionEnabled(bool enabled);
    void setHelperPresent(bool present);

    // /computer on：仅 Disabled 且四项前置通过时启动；同步返回 Starting，hello 在后台。
    CLFComputerUseOperationResult on();
    // /computer off、F12、reset 初版：立即停用/拒新并 generation++；后台有界 shutdown→Disabled/Faulted。
    CLFComputerUseOperationResult requestOff();

    CLFComputerUseState state() const;
    CLFComputerUseUiSnapshot snapshot() const;
    std::string helperVersion() const;
    bool sessionLocked() const;

    // 回调在 Manager 状态锁外调用；相同/旧 revision 不覆盖新；单次注册（传空清除）。
    void setUiListener(std::function<void(const CLFComputerUseUiSnapshot&)> listener);

private:
    CLFComputerUseUiSnapshot publishLocked();
    void deliver(const CLFComputerUseUiSnapshot& snapshot);
    void runStart(std::uint64_t generation);
    void runStop(std::uint64_t generation);

    std::shared_ptr<ICLFCuaBackend> m_backend;
    std::shared_ptr<CLF::CLFCua::ICLFCuaClock> m_clock;
    mutable std::mutex m_mu;
    mutable std::mutex m_callbackMu;
    std::function<void(const CLFComputerUseUiSnapshot&)> m_listener;
    std::uint64_t m_lastDeliveredRevision = 0;

    CLFComputerUseState m_state = CLFComputerUseState::Disabled;
    std::uint64_t m_generation = 0;
    std::string m_reasonCode;
    std::string m_reasonMessage;
    CLFComputerUseObservationState m_observationState = CLFComputerUseObservationState::Closed;
    std::size_t m_deniedCount = 0;
    std::uint64_t m_revision = 0;
    CLFComputerUseUiSnapshot m_lastSnapshot;
    std::string m_helperVersion;
    bool m_sessionLocked = false;

    bool m_masterEnabled = false;
    bool m_modelVisionCapable = false;
    bool m_visionEnabled = false;
    bool m_helperPresent = true;

    std::vector<std::thread> m_workers;
};

} // namespace CLF::CLFCore
