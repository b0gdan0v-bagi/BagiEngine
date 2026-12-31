#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// A file that connects a terminal agent to the editor's MCP server or tells it what the folder is, at @ref path below the project folder
    struct ProjectAgentFile {
        StringView path;
        StringView text;
    };

    /// The name of the server in all three files; the one the editor's "Copy setup" gives `claude mcp add`
    inline constexpr StringView kProjectAgentServerName = "bagi-editor";

    // The files hold no token. The CLI reads the editor's address and token from the environment of the shell it was started in (the two
    // `export` lines of "Copy setup"), so a project folder can be committed or shared. Each CLI spells the substitution its own way; a
    // variable that is not set is the CLI's to report. The text is kept equal to `AGENT_FILES` of `tools/control/bagi_project.py`.
    // Claude Code's file is the only one run against a server; opencode's and Gemini CLI's follow their documentation, and so does
    // Gemini's `context.fileName` that makes it read `AGENTS.md` (opencode reads that file as it is, Claude Code through `CLAUDE.md`).
    // opencode's is the layout of OpenCode 2, which OpenCode 1 cannot read.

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
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "bagi-editor": {
        "type": "remote",
        "oauth": false,
        "url": "{env:BAGI_MCP_URL}",
        "headers": {
          "Authorization": "Bearer {env:BAGI_MCP_TOKEN}"
        }
      }
    }
  }
}
)json";

    inline constexpr StringView kGeminiSettingsJson = R"json({
  "context": {
    "fileName": ["AGENTS.md", "GEMINI.md"]
  },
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

    inline constexpr StringView kProjectAgentsMd = R"md(# This folder is a BagiEngine app

It is an app project: `project.xml`, `config/` (scenes, bindings, node files) and `assets/` (pictures, sounds, screens, scripts). The BagiEngine editor is open on it, and its MCP server `bagi-editor` is connected to this agent.

If the tools of `bagi-editor` are missing, say so and ask the person to press Copy setup in the editor. The shell that started this agent needs BAGI_MCP_URL and BAGI_MCP_TOKEN.

- Start with `guide()` and search with `howto(query)`. The server also offers prompts for the common tasks.
- Read `project_notes()` first. After a change that made a section of the notes false, update it with `project_note_write`: a note is written to disk at once.
- Change the app through the tools of the server. Never edit `project.xml`, `config/*.xml`, node files or `.ui.xml` files by hand, and write no engine code.
- Write scripts with `script_write`.
- Keep what assets are made from (generator scripts, `.blend` files) in `sources/`: no export takes that folder.
- Save only when the person asks.
)md";

    /// Claude Code does not read `AGENTS.md` itself; its own note imports it
    inline constexpr StringView kProjectClaudeMd = R"md(@AGENTS.md
)md";

    /// Written by code: a template cannot carry the JSON files (the writers and the packaging skip dot names), and the two notes are one text for every template
    inline constexpr Array<ProjectAgentFile, 5> kProjectAgentFiles{{
        {".mcp.json", kClaudeMcpJson},
        {"opencode.json", kOpenCodeJson},
        {".gemini/settings.json", kGeminiSettingsJson},
        {"AGENTS.md", kProjectAgentsMd},
        {"CLAUDE.md", kProjectClaudeMd},
    }};

}  // namespace BECore
