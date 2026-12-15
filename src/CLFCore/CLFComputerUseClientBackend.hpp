// CLFComputerUseClientBackend.hpp — 真实 ICLFCuaBackend 适配器：包装 CLFCuaClient（C-high）
// start/shutdown → CLFCuaClient::start/shutdown；call → client.execute（含 scroll 的
// Manager canonical client x/y → helper screen_x/screen_y 转换）。不进入插件 ABI。

#pragma once

#include "CLFCore/CLFComputerUseManager.hpp"
#include "CLFComputerUse/CLFCuaClient.hpp"

namespace CLF::CLFCore {

class CLFComputerUseClientBackend final : public ICLFCuaBackend {
public:
    CLFComputerUseClientBackend();
    ~CLFComputerUseClientBackend() override;
    CLFComputerUseClientBackend(const CLFComputerUseClientBackend&) = delete;
    CLFComputerUseClientBackend& operator=(const CLFComputerUseClientBackend&) = delete;

    CLFCuaBackendStartResult start() override;
    CLFCuaBackendShutdownResult shutdown() override;
    CLF::CLFCua::CLFCuaCallResult call(CLF::CLFCua::CLFCuaMethod method,
                                       const nlohmann::json& params) override;
    bool cancelActive() override;

    // 测试/装配只读：底层 client 状态（不用于绕过 Manager 授权）。
    CLF::CLFCua::CLFCuaClient& client() { return m_client; }
    const CLF::CLFCua::CLFCuaClient& client() const { return m_client; }

private:
    CLF::CLFCua::CLFCuaClient m_client;
};

} // namespace CLF::CLFCore
