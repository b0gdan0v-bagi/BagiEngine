# Restart with MCP keeps the token it has just issued

- Version: 1.90.5
- Entry: mcp-restart-token
- Date: 2026-12-28
- Bump: patch

## Changed
- Terminal: a chat begun again after Stop MCP and Start MCP keeps access to the editor; before, the revoke of its old client ended the new token and the agent got 401. Client names (`terminal-<n>`, `agent-<n>`) no longer repeat within a run of the editor, so Revert in the history cannot take the steps of a client of an earlier server.
- `RevokeMcpTerminalClient(name, generation)` refuses a client of a server that is gone. The form with the name alone is deprecated: pass `McpTerminalEnvironment::generation`.
