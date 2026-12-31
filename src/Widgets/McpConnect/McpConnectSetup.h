#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    struct EditorAgent;

    /// What stands in the preview where the token goes; the real token is only in the text that is copied
    inline constexpr StringView kMcpConnectTokenPlaceholder = "YOUR_TOKEN";

    /// Said under the setup text: the files of a project made by the editor make the `claude mcp add` line and the file blocks unnecessary
    inline constexpr StringView kMcpConnectProjectNote = "A project made by the editor already has .mcp.json, opencode.json and .gemini/settings.json, and the notes AGENTS.md and CLAUDE.md: there "
                                                         "the two export lines are all you need, with OpenCode 2 started as opencode --standalone. Codex has no such file and is "
                                                         "started with the line of its setup.";

    /// The combo's last row, a client the agent list does not describe
    inline constexpr StringView kMcpConnectOtherLabel = "Other MCP client";

    /**
     * @brief The text a person pastes into a terminal to connect @p agent (null: any other client) to the server on @p port.
     *
     * The `export` lines and the comment marks are written here, the rest is the agent's setup parts, so every line of a comment is inert in a POSIX
     * shell. With @ref kMcpConnectTokenPlaceholder as @p token this is the preview the panel shows; the real text goes to the clipboard and
     * nowhere else.
     */
    [[nodiscard]] String MakeMcpConnectSetup(const EditorAgent* agent, uint16_t port, StringView token);

    /// "never" without a call, else "5 s ago", "3 min ago", "2 h ago" or "1 d ago"; a negative age is 0 s
    [[nodiscard]] String FormatMcpCallAge(Optional<int64_t> seconds);

}  // namespace BECore
