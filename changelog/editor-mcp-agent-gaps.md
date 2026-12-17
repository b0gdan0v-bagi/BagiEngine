# Editor MCP: an agent can run the editor's commands, create scenes, import assets, play and run jobs, not only edit what is open

- Version: 0.53.0
- Entry: editor-mcp-agent-gaps
- Date: 2026-12-17
- Bump: minor

## Added
- The editor's own MCP serves the command table and the panel models (`editor_command`, `editor_panels`), `play` / `stop` / `status`, long work as jobs (`job_status`, `job_cancel`, `job_list`), `scene_find`, `scene_duplicate_node`, `asset_list` and `asset_import`, `content_validate` of the whole project (`project: true`), and MCP prompts (`prompts/list`, `prompts/get`). Adapt: nothing; a game's editor serves them as they are.
- New / Open Scene and the list of scenes as editor commands (the Scenes panel); a file from disk is imported into the game's assets as a command.
- `doc_put`, `doc_list_insert` and `doc_list_remove` for configs, the sprite library, screens, node files and materials; `SDLWindowConfig`, `ParticlePresets`, bindings documents, `TextConfig`, `UIStrings` and `project.xml` are editable documents. A game registers a reflected document that does not cook (`EditableConfig<T>`) or a declared shape for its own hand-read XML file. Adapt: nothing, or register a game's own file to make it editable.
- `IGame::AgentsEditContent()` (editor builds): true tells a chat's agent that the task is the game's content through the editor's tools, never its code; the demo says yes. Adapt: a content showcase game overrides it under `#if BE_WITH_EDITOR`.
- A new project gets `AGENTS.md`, `CLAUDE.md` and a Gemini context; the guide is built per server, with `howto(query)` search and `next` hints; the agent eval (`tools/control/eval/`) measures success, calls and bytes per scenario.

## Changed
- An MCP call with an argument the tool's schema lacks is refused (`invalid_params: <tool> has no argument '<name>'; it takes: ...`) instead of being dropped; `scene_add_component` takes `component`. `doc_list` lists the game's content only unless `scope` is `all` or `editor`. Adapt: an agent or script that sent extra arguments drops them.
- The compose field under a chat's terminal is gone: the insert buttons paste straight into the program.
