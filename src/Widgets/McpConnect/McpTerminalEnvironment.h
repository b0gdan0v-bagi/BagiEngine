#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The variables a chat's program reads the server's address and its token from; the agent files of a project and the agent list name them
    inline constexpr StringView kMcpUrlVariable = "BAGI_MCP_URL";
    inline constexpr StringView kMcpTokenVariable = "BAGI_MCP_TOKEN";

    /// What a program the editor starts needs to reach its MCP server as a client of its own: a secret, so it goes into that program's
    /// environment and nowhere else
    struct McpTerminalEnvironment {
        String url;
        String token;
        /// The MCP client the token belongs to (`terminal-<n>`), what `RevokeMcpTerminalClient` takes; not a secret, and not issued again in
        /// this run, by the server after this one either
        String clientName;
        /// `McpConnectHost::GetGeneration()` when the token was issued: a token whose generation is not the host's now belongs to a server that is gone
        uint32_t generation = 0;
    };

    /// What a chat needs to know of the editor's MCP server to decide whether it may start and whether its token still means anything
    struct McpServerState {
        bool listening = false;
        uint32_t generation = 0;
        uint16_t port = 0;  ///< where it listens; a port and not the address, since the state is asked every frame
    };

    /// The address of the editor's MCP server that listens on @p port
    [[nodiscard]] String MakeMcpServerUrl(uint16_t port);

    /// The state of the server of `McpConnectHost`: `listening` is false while there is none, it does not listen, or the build has no remote control
    [[nodiscard]] McpServerState GetMcpServerState();

    /// The address of the server of `McpConnectHost`, a token issued to a new client (`terminal-<n>`) by this call and that client's name, for the
    /// environment of a chat window (`BAGI_MCP_URL`, `BAGI_MCP_TOKEN`). None while there is no server or it does not listen
    [[nodiscard]] Optional<McpTerminalEnvironment> IssueMcpTerminalEnvironment();

    /// Ends the token of the client @p name that IssueMcpTerminalEnvironment() named under @p generation. False for a name of another prefix (the
    /// Terminal can never end the token of a client the MCP panel issued), for a generation that is not the host's now (that server is gone with
    /// its tokens), for a client already revoked or gone, and without a server
    bool RevokeMcpTerminalClient(StringView name, uint32_t generation);

    /// Revokes on whatever server the host has now, even one that did not issue @p name
    [[deprecated("use RevokeMcpTerminalClient(name, generation)")]] bool RevokeMcpTerminalClient(StringView name);

}  // namespace BECore
