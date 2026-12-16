#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// A file that connects a terminal agent to the editor's MCP server, at @ref path below the project folder
    struct ProjectAgentFile {
        StringView path;
        StringView text;
    };

    /// The name of the server in all three files; the one the editor's "Copy setup" gives `claude mcp add`
    inline constexpr StringView kProjectAgentServerName = "bagi-editor";

    // The files hold no token. The CLI reads the editor's address and token from the environment of the shell it was started in (the two
    // `export` lines of "Copy setup"), so a project folder can be committed or shared. Each CLI spells the substitution its own way; a
    // variable that is not set is the CLI's to report. The text is kept equal to `AGENT_FILES` of `tools/control/bagi_project.py`.
    // Claude Code's file is the only one run against a server; opencode's and Gemini CLI's follow their documentation.

    inline constexpr StringView kClaudeMcpJson = R"json({
  "mcpServers": {
    "bagi-editor": {
      "type": "http",
      "url": "${BAGI_MCP_URL:-http://127.0.0.1:8767/mcp}",
      "headers": {
        "Authorization": "Bearer ${BAGI_MCP_TOKEN}"
      }
    }
  }
}
)json";

    inline constexpr StringView kOpenCodeJson = R"json({
  "mcp": {
    "bagi-editor": {
      "type": "remote",
      "url": "{env:BAGI_MCP_URL}",
      "headers": {
        "Authorization": "Bearer {env:BAGI_MCP_TOKEN}"
      }
    }
  }
}
)json";

    inline constexpr StringView kGeminiSettingsJson = R"json({
  "mcpServers": {
    "bagi-editor": {
      "httpUrl": "$BAGI_MCP_URL",
      "headers": {
        "Authorization": "Bearer $BAGI_MCP_TOKEN"
      }
    }
  }
}
)json";

    /// Written into every new project by code: a template folder cannot carry them, for both writers of a project and the packaging skip names that start with a dot
    inline constexpr Array<ProjectAgentFile, 3> kProjectAgentFiles{{
        {".mcp.json", kClaudeMcpJson},
        {"opencode.json", kOpenCodeJson},
        {".gemini/settings.json", kGeminiSettingsJson},
    }};

}  // namespace BECore
