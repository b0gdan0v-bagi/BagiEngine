#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The agents the MCP panel can write a setup text for
    CORE_ENUM(McpConnectAgent, uint8_t, ClaudeCode, OpenCode, GeminiCli, Other)

    /// What stands in the preview where the token goes; the real token is only in the text that is copied
    inline constexpr StringView kMcpConnectTokenPlaceholder = "YOUR_TOKEN";

    /// Said under the setup text: the files of a project made by the editor make the `claude mcp add` line and the file blocks unnecessary
    inline constexpr StringView kMcpConnectProjectNote = "A project made by the editor already has .mcp.json, opencode.json and .gemini/settings.json, and the notes AGENTS.md and CLAUDE.md: there "
                                                         "the two export lines are all you need, with OpenCode 2 started as opencode --standalone.";

    /// The stable key of @p agent (`claude-code`, `opencode`, `gemini-cli`, `other`)
    [[nodiscard]] StringView GetMcpConnectAgentKey(McpConnectAgent agent);

    /// The agent a key names; none for any other text
    [[nodiscard]] Optional<McpConnectAgent> FindMcpConnectAgentByKey(StringView key);

    /// The name the panel's combo shows
    [[nodiscard]] StringView GetMcpConnectAgentLabel(McpConnectAgent agent);

    /**
     * @brief The text a person pastes into a terminal to connect @p agent to the server on @p port.
     *
     * Every line is valid in a POSIX shell: a file's block is in comment lines, so a whole paste runs only the `export` lines (and the Claude
     * Code `claude mcp add`). With @ref kMcpConnectTokenPlaceholder as @p token this is the preview the panel shows; the real text goes to the
     * clipboard and nowhere else.
     */
    [[nodiscard]] String MakeMcpConnectSetup(McpConnectAgent agent, uint16_t port, StringView token);

    /// "never" without a call, else "5 s ago", "3 min ago", "2 h ago" or "1 d ago"; a negative age is 0 s
    [[nodiscard]] String FormatMcpCallAge(Optional<int64_t> seconds);

}  // namespace BECore
