#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// What a program the editor starts needs to reach its MCP server as a client of its own: a secret, so it goes into that program's
    /// environment and nowhere else
    struct McpTerminalEnvironment {
        String url;
        String token;
        /// The MCP client the token belongs to (`terminal-<n>`), what `RevokeMcpTerminalClient` takes; not a secret
        String clientName;
    };

    /// The address of the server of `McpConnectHost`, a token issued to a new client (`terminal-<n>`) by this call and that client's name, for the
    /// environment of a tab of the Terminal panel (`BAGI_MCP_URL`, `BAGI_MCP_TOKEN`). None while there is no server or it does not listen
    [[nodiscard]] Optional<McpTerminalEnvironment> IssueMcpTerminalEnvironment();

    /// Ends the token of the client @p name that IssueMcpTerminalEnvironment() named. False for a name of another prefix (the Terminal can never end
    /// the token of a client the MCP panel issued), for a client already revoked or gone, and without a server
    bool RevokeMcpTerminalClient(StringView name);

}  // namespace BECore
