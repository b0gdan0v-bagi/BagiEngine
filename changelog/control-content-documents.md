# Control API: configs, node files, the sprite library and .ui.xml screens are edited by property path

- Version: 0.31.32
- Entry: control-content-documents
- Date: 2026-11-30
- Bump: patch

## Added
- The `doc_*` control methods (`doc_list`, `doc_open`, `doc_get`, `doc_set`, `doc_snapshot`, `doc_save`) edit the reflected configs, the active scene, node files (prefabs), the sprite library and `.ui.xml` screens by property path, with the write rules of `scene_set` and the content overlay (`.claude/rules/control-document-api.md`); `editor_state` lists the kinds `config`, `library` and `uiDocument` besides `scene` and `nodeFile`, and the MCP bridge offers the methods. Adapt: nothing; a game's tools that patched these files as XML can move to `doc_set`.
- `CoreManager::GetContentDocuments()`, the registry of the document sources, and `PrepareConfigWrite()` / `kSavedFilesPersist` in `ConfigManager.h` for a save that keeps the file's layout. Adapt: nothing.

## Changed
- The Config Editor and Sprite Library panels share their document sessions with the control methods, so an edit over the control API shows in an open panel and the other way round; `SceneSavedEvent` is sent by `doc_save` of the scene too. Adapt: nothing.
