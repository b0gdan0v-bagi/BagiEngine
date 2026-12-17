# Editor: chat windows, a Chat workspace and menus by category

- Version: 0.52.2
- Entry: editor-agent-ux
- Date: 2026-12-16
- Bump: patch

## Added
- The editor's agent chats are windows of their own (`TerminalChats`, the chat model and `TerminalChatPanel.xml`) with a New chat dialog; the MCP gate is per chat and the start line of an agent shows the hint and the approval.
- A Chat workspace (one agent beside the viewport) with its ready layout, a command and a toolbar button; `--chat` opens it, and chat windows dock into it.
- A category on every editor command and panel: `BE_EDITOR_COMMAND` carries a category tag, the generator and the command table read it, the panel format has a `category` attribute, the palette shows it and the menu bar and toolbar group by it (a Todo button and a Speed dropdown on the toolbar).

## Changed
- The inner-tab Terminal panel is gone, replaced by the chat windows. Adapt: a game's editor layout that names the Terminal panel id opens the chat windows now.
