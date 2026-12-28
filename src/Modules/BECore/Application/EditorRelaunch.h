#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The environment variable a relaunch hands the MCP tokens to the new program in, as MakeMcpHandoverText() writes them.
     *
     * The tokens are secrets: never an argument, a log line or a file. The new program takes the variable at its start, before it can start a
     * process that would inherit it.
     */
    inline constexpr StringView kMcpHandoverVariable = "BAGI_MCP_HANDOVER";

    /// A token the editor's MCP server issued to a client, and the client's name
    struct McpIssuedToken {
        String name;
        String token;
    };

    /// What the MCP server of a relaunched editor needs so that the clients of the old one still reach it
    struct McpHandover {
        /// The lasting token: a run whose editor folder is its own has no file the new program would find it in
        String token;
        /// The number of the last name handed out, so that no name is used again
        uint32_t lastIssued = 0;
        /// Oldest first
        Vector<McpIssuedToken> clients;
    };

    [[nodiscard]] String MakeMcpHandoverText(const McpHandover& handover);

    /// Nothing for a text that is not wholly what MakeMcpHandoverText() writes
    [[nodiscard]] Optional<McpHandover> ReadMcpHandoverText(StringView text);

    /// What the program that replaces an editor differs in from it
    struct EditorRelaunch {
        /// Another project to open; nothing for the same one
        Optional<String> projectFolder;
        /// The port the MCP server holds; nothing without one
        Optional<uint16_t> mcpPort;
        /// The port the control server holds; only for a start that asked for the control API, which the new program then asks for too
        Optional<uint16_t> controlPort;
        /// The working folder the replaced program was started in, which its relative paths were written for; empty leaves them as they are
        String startFolder;
    };

    /**
     * @brief @p programPath (`argv[0]`) made absolute by the working folder when a file is there, on Windows also with `.exe`; else as given,
     * since a bare name may have been found on the search path.
     */
    [[nodiscard]] String AbsoluteProgramPath(StringView programPath);

    /**
     * @brief The arguments, without the program, of the editor that replaces a program started with @p current.
     *
     * A server keeps its port. A replay and a recording are of the run that ends, so they are not carried over, and neither is the content overlay
     * to another project. A relative `--project=` or `--content-overlay=` is resolved against EditorRelaunch::startFolder: the replaced program may
     * have left that folder. Every other argument stays.
     */
    [[nodiscard]] Vector<String> MakeRelaunchArguments(Span<const String> current, const EditorRelaunch& relaunch);

}  // namespace BECore
