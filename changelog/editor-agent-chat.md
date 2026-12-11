# Editor: no agent chat: Claude cannot be asked from the editor to change the scene and assets (chat panel, sidecar over the control API)

- Version: 0.46.1
- Entry: editor-agent-chat
- Date: 2026-12-11
- Bump: patch

## Added
- The editor's Chat panel (`src/Widgets/AgentChat`, the widget folder `AgentChat`) talks to an agent sidecar (`tools/agentchat`: a bridge, the `claude_code` and `agent_sdk` backends, a fake backend, an MCP tool server over the control API); each turn is one edit group that the tool server opens and commits, a panel button "Revert turn" undoes the agent's newest step, and the panel shows the usage of a turn. Adapt: nothing; a game that lists its editor widgets in its own `WidgetsConfig.xml` adds the panel there to have it.
- Control methods `editor_selection` (the Scene Editor's selection as a read) and `viewport_screenshot` (the Viewport's render target as a PNG), and the `agentchat_*` methods of the chat session (`.claude/rules/control-editor-api.md`). Adapt: nothing.
