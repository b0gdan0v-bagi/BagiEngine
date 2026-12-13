# Web editor: a remote MCP gateway with a browser tab link, and a Chat editor layout

- Version: 0.49.11
- Entry: web-agent-studio
- Date: 2026-12-13
- Bump: patch

## Added
- `tools/agentremote`: a gateway that serves a narrowed list of the agent's tools over MCP Streamable HTTP, with a bearer token per user and limits, and routes a token to that user's web editor tab. The contract a host keeps is in its `CLAUDE.md`, "Mounting".
- A web Debug editor page opened with `?control=host` links to the gateway of its own origin.
- A `Chat` editor layout: the game picture beside or above the Agent Chat, **Open editor**, and a tap on a node cites it in the chat. `View > Layout > Chat` chooses it.
- `config/EditorConfig.xml`: `layout` says what a fresh editor opens in (`Auto`, `Desktop`, `Phone`, `Chat`); a game's own file replaces the engine's.
