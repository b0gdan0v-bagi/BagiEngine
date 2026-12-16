# Editor chat: claude finds the editor's MCP server in any folder

- Version: 0.52.5
- Entry: editor-chat-sees-mcp
- Date: 2026-12-16
- Bump: patch

## Changed
- A Claude chat gets the `bagi-editor` server on its command line (`--mcp-config` over the chat's `BAGI_MCP_URL` / `BAGI_MCP_TOKEN`),
  so it sees the editor's tools with no project open; before, it started in the home folder, found no `.mcp.json` and had no server.
- A chat without a project starts in the outermost content root (the engine's checkout for the demo), home in a sealed package.
- A chat no longer inherits an outer IDE's variables (`CLAUDE_CODE_SSE_PORT`, `CLAUDECODE`, `VSCODE_*`, `TERM_PROGRAM`, `GIT_ASKPASS`):
  started from VS Code's terminal, claude attached to VS Code and took its open file as context.
- The MCP panel's setup text for an outside agent is under a closed "External agent" section.
