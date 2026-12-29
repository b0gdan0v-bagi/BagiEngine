#pragma once

#include <BECore/Utils/Singleton.h>
#include <cstdint>

namespace BECore {

    class McpServer;

    /**
     * @brief The editor's MCP server as the MCP panel sees it: `ControlServerHost` sets it when the server starts and clears it before the server ends.
     *
     * The panel and the Terminal's MCP environment read the server only through this. Main thread only.
     */
    class McpConnectHost : public Singleton<McpConnectHost> {
    public:
        /// The running server, which must outlive its use here; null when there is none. Every call starts a new generation, so a server that
        /// ends and one that starts after it (the same address, perhaps) are told apart by a holder of a token of the first.
        /// The server that goes must still be alive: the number of its last client name is carried to the next one, so that no name is issued
        /// twice in a run (the edit history tells authors apart by name)
        void SetServer(McpServer* server);

        [[nodiscard]] McpServer* GetServer() const {
            return _server;
        }

        /// How many times `SetServer` was called: a token issued under one number is dead under another (the server that issued it is gone)
        [[nodiscard]] uint32_t GetGeneration() const {
            return _generation;
        }

    private:
        McpServer* _server = nullptr;
        uint32_t _generation = 0;
        [[maybe_unused]] uint32_t _lastIssued = 0;  // unused without remote control
    };

}  // namespace BECore
