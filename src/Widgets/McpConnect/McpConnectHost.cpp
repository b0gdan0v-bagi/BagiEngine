#include "McpConnectHost.h"

#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#endif

namespace BECore {

    void McpConnectHost::SetServer(McpServer* server) {
#if BE_WITH_REMOTE_CONTROL
        if (_server != nullptr) {
            // The handover holds tokens: only the number is kept
            _lastIssued = std::max(_lastIssued, _server->ExportHandover().lastIssued);
        }
        if (server != nullptr) {
            server->RestoreClients(McpHandover{.lastIssued = _lastIssued});
        }
#endif
        _server = server;
        ++_generation;
    }

}  // namespace BECore
