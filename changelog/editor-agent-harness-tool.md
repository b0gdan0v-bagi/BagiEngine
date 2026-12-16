# Editor: a tool for agent harnesses: MCP switch and journal, per-client tokens, a desktop Terminal panel

- Version: 0.50.14
- Entry: editor-agent-harness-tool
- Date: 2026-12-15
- Bump: patch

## Added
- `McpServer` issues a token per client (`IssueClient(prefix)`, `RevokeClient(name)`, `GetClientNames()`) and
  writes a journal of every `tools/call` (`McpJournal`: call, params without the token, result or error, time);
  the Console has an `Agent` category over it. `StopMcpServerRequestEvent` stops the server. Adapt: nothing.
- The Chat panel has Start MCP / Stop MCP and Copy setup (two `export` lines and a `claude mcp add` line with a
  token made for that press); Preferences have Autostart MCP (`EditorSettings::autostartMcp`, off by default).
  Adapt: nothing.
- A new project (`ProjectTemplates`, `project_new`) holds `.mcp.json`, `opencode.json` and
  `.gemini/settings.json` that name the server `bagi-editor` from `BAGI_MCP_URL` / `BAGI_MCP_TOKEN`, with no
  secret in them; the engine's checkout has its own `.mcp.json`. Adapt: nothing.
- The desktop editor has a Terminal panel (View > Terminal; macOS and Linux): a `$SHELL` in a pseudo-terminal
  in the project folder with the MCP variables and a token of its own, drawn through libvterm 0.3.3 (vendored,
  MIT, a row in `THIRD_PARTY_NOTICES.md`). Hidden in the browser editor. Adapt: nothing.

## Changed
- Nothing connects the Chat panel's agent at start: `EditorConfig::agentAutoConnect` is read and ignored for one
  merge, and `export.py build --app --chat` no longer writes it. Adapt: a game whose own `EditorConfig.xml` says
  `agentAutoConnect` removes the attribute before the next merge.
