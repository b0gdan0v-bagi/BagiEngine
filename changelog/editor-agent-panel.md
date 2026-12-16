# Editor: one place for agents: Terminal tabs with an agent launcher, an MCP connection panel, the Agents layout; the Chat panel removed

- Version: 0.51.0
- Entry: editor-agent-panel
- Date: 2026-12-16
- Bump: minor

## Added
- The Terminal panel has tabs: "+" starts a Shell, Claude, OpenCode or Gemini (those found on `PATH`) in the
  project folder with the editor's MCP variables and a token of its own per tab; closing a tab revokes it. A
  compose field sends text with Insert selection as a bracketed paste; Revert undoes what that tab's agent
  changed (its edit group). Desktop only. Adapt: nothing.
- The MCP Connect panel (`McpConnectPanel.xml`): MCP on / off, the address, Autostart, the clients with their
  last call and errors (`McpJournal::GetClientStats`) and Revoke, and Copy setup per agent. An issued client's
  changes are an edit group committed after a pause of `McpServer::kGroupIdleCommit`. Adapt: nothing.
- The Agents workspace docks the Terminal and the Todo panel; an entry card can start an agent on it.
  Adapt: nothing.

## Breaking
- The Chat panel, its runner and the `tools/agentchat` sidecar are removed, and so is the Chat layout; the MCP
  profile is built from `tools/control/`. `EditorConfig::agentAutoConnect` is gone: a stored `chat` layout or an
  `agentAutoConnect` key loads with a warning and the default. Adapt: a game drops `agentAutoConnect` and
  `layout="Chat"` from its own `EditorConfig.xml` and any C++ use of `EditorConfig::agentAutoConnect`, and opens
  the Terminal or the Agents workspace instead of the Chat panel.
