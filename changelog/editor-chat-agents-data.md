# The agents of New chat and Copy setup are a list in a file, and you can add your own

- Version: 1.122.0
- Entry: editor-chat-agents-data
- Date: 2026-12-31
- Bump: minor

## Added
- `config/EditorAgents.xml`: the agents of **New chat** and **Copy setup** as data, each with its program, its arguments and its setup text.
- `EditorAgents.xml` in the editor's own folder adds an agent or replaces one of the engine's by key, with no build. An entry with a mistake is left out alone, with a message that names it. The guide says how: `docs/guide/agent-setup.md`, "Add an agent of your own".

## Changed
- **Copy setup** offers the agents you added too. The start lines and setup texts of Claude, OpenCode and Gemini are as before.
- A chat or a remembered program whose agent is not in the list now stays in `terminal.json`.
- A file `EditorAgents.xml` of an app or a project is never read, because the list names the programs the editor starts.
