// CLFComputerUseManager.hpp — CUA 产品会话 Manager（设计 v1.1 §2.2/§3.1/§4；C-high 切片）
// 本文件是 core 自有 C++ 接口（不跨 DLL ABI、不进入插件 API）。当前切片先落：
//   - 可注入 ICLFCuaBackend（start/shutdown/call）与 ICLFCuaClock（复用 CLF::CLFCua）
//   - Disabled/Starting/Ready/Stopping/Faulted 状态机、generation、快照 revision
//   - 逐次 on 前置门禁（master/视觉模型/vision/helper present）
//   - 非阻塞后台 start/shutdown；旧 generation 结果忽略；UI 快照锁外回调
//   - list_windows：随机 nonce 窗口 token（绝不透出裸 HWND）+ 元数据净化/新列表替换旧 token
// 逐次确认/观察 Armed/工具 authorize 在后续切片接入，本切片不声称那些用例通过。

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "CLFComputerUse/CLFCuaClient.hpp"
#include "CLFTypes/CLFImageInput.hpp"

namespace CLF::CLFCore {

enum class CLFComputerUseState { Disabled, Starting, Ready, Stopping, Faulted };
enum class CLFComputerUseObservationState { Closed, Captured, Armed };

enum class CLFCuaConfirmDecision { Allow, Deny, Timeout, Cancel };

// 确认请求只带脱敏展示字段与动作类别；绝不包含 type_text 正文、裸 HWND、路径。
struct CLFComputerUseConfirmRequest {
    std::string m_windowToken;
    std::string m_title;
    std::string m_app;
    std::uint64_t m_pid = 0;
    std::string m_action; // screenshot / click / scroll / type_text / press_key
};
using CLFComputerUseConfirmHandler =
    std::function<CLFCuaConfirmDecision(const CLFComputerUseConfirmRequest&)>;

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
    virtual CLF::CLFCua::CLFCuaCallResult call(CLF::CLFCua::CLFCuaMethod method,
                                               const nlohmann::json& params) = 0;
    // 对在途 helper 请求发送独立 cancel（新 id）；默认不支持=不打断，由后端返回真实终态。
    virtual bool cancelActive() { return false; }
};

struct CLFComputerUseOperationResult {
    bool m_ok = false;
    std::string m_errorCode;
    std::string m_message;
};

struct CLFComputerUseListResult {
    bool m_ok = false;
    std::string m_errorCode;
    std::string m_message;
    nlohmann::json m_json = nlohmann::json::object();
};

struct CLFComputerUseToolResult {
    bool m_ok = false;
    std::string m_errorCode;
    std::string m_message;
    nlohmann::json m_json = nlohmann::json::object();
};

// Captured/Armed 内部观察（后续 manifest/Attempt 消费；不作为 UI 快照/normal日志输出）。
struct CLFComputerUseObservation {
    CLFComputerUseObservationState m_state = CLFComputerUseObservationState::Closed;
    std::uint64_t m_captureSeq = 0;
    std::string m_captureId;
    std::string m_windowToken;
    std::string m_pngPath;
    std::uint64_t m_pngSizeBytes = 0;
    int m_shotWidth = 0;
    int m_shotHeight = 0;
    int m_clientWidth = 0;
    int m_clientHeight = 0;
    int m_dpi = 96;
    bool m_scaled = false;
    std::uint64_t m_boundResponseId = 0;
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

// C-high Attempt：Manager 在 prepare 期完成一次授权/确认并立即 Close 观察；run 期只执行
// 已授权的 canonical backend call。可在执行前取消（绝不 dispatch）；在途取消转发
// ICLFCuaBackend::cancelActive，execute 仍返回 helper 的真实终态（可能 partial/uncertain）。
class CLFComputerUseAttempt {
public:
    ~CLFComputerUseAttempt();
    CLFComputerUseAttempt(const CLFComputerUseAttempt&) = delete;
    CLFComputerUseAttempt& operator=(const CLFComputerUseAttempt&) = delete;

    bool ready() const;       // true=已授权且尚未执行；false=不可执行（错误/已取消/已完成）
    bool cancelRequested() const;
    CLFComputerUseToolResult execute(); // 至多一次真实 dispatch；重复调用幂等返回已存结果
    CLFComputerUseToolResult cancel();  // 执行前取消→cancelled 且零 dispatch；在途→转发 cancel

private:
    struct Impl;
    explicit CLFComputerUseAttempt(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
    friend class CLFComputerUseManager;
};

class CLFComputerUseManager : public ICLFImageDeliveryObserver {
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
    // computer_list_windows：Ready 时调用 backend.call(ListWindows,{})；成功将 helper 的裸 HWND
    // 映射成随机 nonce token（只返回 token 元数据），新列表使全部旧 token/观察失效并重置 denied。
    CLFComputerUseListResult listWindows();
    // computer_screenshot：一次新的截图确认→通过后先 Close 旧观察→backend.call(Screenshot)→Captured。
    // 拒绝/超时记该 window token denied；后续同 token 直接 CUA_ACCESS_DENIED 不再弹确认。
    void setConfirmHandler(CLFComputerUseConfirmHandler handler);
    CLFComputerUseToolResult screenshot(const std::string& windowToken);
    // screenshot Attempt：prepare 期确认/复验并立即 Close 旧观察（允许才 ready）；run 期
    // execute 才调 backend Screenshot、校验结果并安装 Captured Observation；可取消同输入 Attempt。
    std::shared_ptr<CLFComputerUseAttempt> prepareScreenshotAttempt(const std::string& windowToken);
    // 输入 Attempt：prepare 内完成严格参数校验→脱敏确认→允许后复验并立即 Close/发布；
    // 拒绝/超时/静态错误返回 not-ready Attempt（其 execute 幂等返回同一错误，零 backend）。
    // ready Attempt 的 execute 才调用 backend；cancel 见 CLFComputerUseAttempt。
    std::shared_ptr<CLFComputerUseAttempt> prepareInputAttempt(const std::string& action,
                                                               const std::string& windowToken,
                                                               const nlohmann::json& args,
                                                               std::uint64_t responseId);
    // F12 提示：prepareInputAttempt 正在等待用户确认（可据此把拒绝升级为 Cancel）。
    bool inputConfirmationPending() const {
        return m_inputConfirmPending.load(std::memory_order_acquire);
    }
    // 输入四类：click/scroll/type_text/press_key。严格参数校验→Armed/responseId/窗口静态验证→
    // 本次动作确认（脱敏）→允许后复验并立即 Close 观察（拒绝也 Close）→参数映射→backend.call→
    // 统一结果映射（dispatched_unverified/partial/cancelled/uncertain/error）。拒绝/超时记 token denied。
    CLFComputerUseToolResult input(const std::string& action, const std::string& windowToken,
                                   const nlohmann::json& args, std::uint64_t responseId);
    // 只读内部观察副本（captureId/path 等仅供 Executor/Attempt/manifest 后续使用）。
    CLFComputerUseObservation observation() const;
    // /vision off/on 或模型能力变化：关闭仍存活的 Captured/Armed；不清 captureSeq。
    void onImageGateChanged();
    // 多模态 v2.4 §4.11：只有当前 generation+captureSeq/path/source 匹配 Captured 的清单项才
    // Captured→Armed 并绑定 responseId；零/旧/伪造 tag 忽略；responseId==0 不武装。
    void onImagesDelivered(const CLFImageDeliveryManifest& manifest, std::uint64_t responseId) override;
    // 仅过期仍 Armed 且绑定该 responseId 的观察；本批新采集 Captured 保留；重复/旧 id 幂等。
    void onResponseFinished(std::uint64_t responseId) override;
    // 任意回合退出原因：关闭 Captured/Armed 并清绑定批号（不清 captureSeq，不改 Ready）。
    void onTurnEnded(CLFImageTurnEndReason reason) override;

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

    struct RawWindow {
        std::string m_rawId; // helper wire window_id（私有不外露）
        std::uint64_t m_pid = 0;
        std::string m_title;
        std::string m_app;
        int m_clientWidth = 0;
        int m_clientHeight = 0;
        bool m_minimized = false;
    };
    std::map<std::string, RawWindow> m_windows; // opaque random token -> raw identity
    std::mutex m_callMu;                        // 串行化 backend.call（不持状态锁等后端）
    std::mutex m_confirmMu;                     // 每次至多一个确认（不阻塞 listWindows/off）
    std::atomic<bool> m_inputConfirmPending{false};
    CLFComputerUseConfirmHandler m_confirm;
    std::set<std::string> m_deniedTokens;
    CLFComputerUseObservation m_observation;
    std::uint64_t m_captureSeq = 0;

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
