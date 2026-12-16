# Editor: a Todo panel: file entries, follow entries and workers, sign in, without an agent

- Version: 0.50.15
- Entry: editor-todo
- Date: 2026-12-16
- Bump: patch

## Added
- The desktop editor has a Todo panel (`config/panels/TodoPanel.xml`, View menu): a New entry form with the
  context of the editor (selected node, scene, asset, last viewport capture, engine branch and commit), an
  outbox that keeps entries filed offline, an Entries tab that polls the store and shows an entry's history,
  a Workers tab over `worker.py list --json` (only in a checkout of the engine) and a Sign in flow from the
  editor through the browser. The store is reached over its HTTP API with the person's own token, off the main
  thread. Adapt: nothing.
- `RemoteControl` has a small HTTP client (`HttpClient`, `HttpClientMessage`, with the fuzz target
  `FuzzHttpResponse`): no redirects followed, identity encoding only. Adapt: nothing.
- The control method `editor_context` answers the same context the Todo form sends (one `TodoContextSource`);
  no MCP tool serves it yet. Adapt: nothing.
- `PanelTab::selectedBind` (a bool field written with whether the tab is selected), `AssetSelectedEvent` of the
  Asset Browser, `ReadGitCommit` / `EngineRepositoryStart` and `GetLastViewportCapture`. Adapt: nothing.
