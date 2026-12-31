#include "McpTerminalEnvironment.h"

#include <Widgets/McpConnect/McpConnectHost.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#endif

namespace BECore {

#if BE_WITH_REMOTE_CONTROL
    namespace {

        constexpr StringView kTerminalClientPrefix = "terminal";

    }  // namespace
#endif

    String MakeMcpServerUrl(uint16_t port) {
        return Format("http://127.0.0.1:{}/mcp", port);
    }

    Optional<McpTerminalEnvironment> IssueMcpTerminalEnvironment() {
#if BE_WITH_REMOTE_CONTROL
        McpServer* const server = McpConnectHost::GetInstance().GetServer();
        if (server != nullptr && server->IsRunning()) {
            McpServer::IssuedClient client = server->IssueClient(kTerminalClientPrefix, McpClientLifetime::EndsWithEditor);
            return McpTerminalEnvironment{MakeMcpServerUrl(server->GetPort()), std::move(client.token), std::move(client.name), McpConnectHost::GetInstance().GetGeneration()};
        }
#endif
        return std::nullopt;
    }

    McpServerState GetMcpServerState() {
        McpServerState state;
        state.generation = McpConnectHost::GetInstance().GetGeneration();
#if BE_WITH_REMOTE_CONTROL
        const McpServer* const server = McpConnectHost::GetInstance().GetServer();
        state.listening = server != nullptr && server->IsRunning();
        state.port = state.listening ? server->GetPort() : 0;
#endif
        return state;
    }

    bool RevokeMcpTerminalClient(StringView name, uint32_t generation) {
        if (generation != McpConnectHost::GetInstance().GetGeneration()) {
            return false;
        }
#if BE_WITH_REMOTE_CONTROL
        McpServer* const server = McpConnectHost::GetInstance().GetServer();
        // The prefix and the dash: `terminal-3`, not `terminals-3` or the panel's `agent-3`
        const bool isTerminalClient = name.size() > kTerminalClientPrefix.size() && name.starts_with(kTerminalClientPrefix) && name[kTerminalClientPrefix.size()] == '-';
        if (isTerminalClient && server != nullptr) {
            return server->RevokeClient(name);
        }
#else
        static_cast<void>(name);
#endif
        return false;
    }

    bool RevokeMcpTerminalClient(StringView name) {
        return RevokeMcpTerminalClient(name, McpConnectHost::GetInstance().GetGeneration());
    }

}  // namespace BECore
