# An agent in the editor learns what the program is, waits for an app's jobs and keeps notes on the project

- Version: 1.126.0
- Entry: engine-mcp-app-guide
- Date: 2026-12-31
- Bump: minor

## Added
- `guide("app")` of the editor's MCP server: the name and version of the program, its documents and how to open one, its panels. It needs no work of the app's author.
- An app's own guide for agents: topics in `mcp/guide/<topic>.md`, exported by `tools/control/export_app_guide.py` to `assets/mcp/app.json`, with the ctest `<Name>McpGuideCheck`. `NEW_APP.md`, "A guide for the agents in the editor", says how.
- A command of an app's document can declare its job: `editor_command` then answers `job`, and `job_status` waits for its end.
- `project_notes` and `project_note_write`: an agent keeps what it learned about a project in `PROJECT_NOTES.md` of the project folder. No export takes the file, and a save says when the notes are older than the content.

## Changed
- `document.open` of a name that opens nothing answers the error `open_failed` with the form `kind/name`. Before, it answered `ran: true`.
