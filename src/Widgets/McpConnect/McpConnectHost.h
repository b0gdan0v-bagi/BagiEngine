#pragma once

#include <BECore/Utils/Singleton.h>

namespace BECore {

    class McpServer;

    /**
     * @brief The editor's MCP server as the MCP panel sees it: `Application` sets it when the server starts and clears it before the server ends.
     *
     * The panel reads the server only through this and never through the chat's runner, which `editor-agent-chat-remove` deletes. Main thread only.
     */
    class McpConnectHost : public Singleton<McpConnectHost> {
    public:
        /// The running server, which must outlive its use here; null when there is none
        void SetServer(McpServer* server) {
            _server = server;
        }

        [[nodiscard]] McpServer* GetServer() const {
            return _server;
        }

    private:
        McpServer* _server = nullptr;
    };

}  // namespace BECore
