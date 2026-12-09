# Web editor: edits made in a browser are kept across reloads and can reach the repository

- Version: 0.45.18
- Entry: web-editor-authoring
- Date: 2026-12-09
- Bump: patch

## Added
- An editor page keeps its edits: the page's edit layer folder (`web/edits.js`, a second IndexedDB database per game and page, the IDBFS machinery shared with saves in `web/kept_folder.js`) is the content overlay of the page, and `BECore/FileSystem/EditLayer.h` reports its state to C++ (`GetEditLayerState`, `RequestEditLayerDiscard`, `WebEditLayerDirectory`, `--content-overlay`). Adapt: nothing; a game's editor page gets it with its next web build.
- File > Export Changes (`editLayer.export`) downloads the kept edits as a package, File > Discard My Edits (`editLayer.discard`) drops them; both are offered only by a browser host (`IsEditorCommandAvailable`). Adapt: nothing; a game's own panel asset may name the two ids.
- `tools/webedit/apply_edits.py` applies an edits package to a game's checkout all or nothing, against the build the edits were made on, migrating the package's xml files to the current `kContentVersion` (`tools/webedit/CLAUDE.md`). Adapt: a game applies a downloaded package with it.
- The layer records the build its edits were made on; a page started on another build shows a window with Export Changes, Discard My Edits and Keep Editing and never drops the layer by itself, and the export names the recorded build. Adapt: nothing.
- The browser smoke check (11) of the whole way (edit, reload, export, apply, a newer deploy) and the `edits` option of a target's `smoke` in `web/targets.json`. Adapt: a game's editor target may set `"edits": true` (it needs the Playwright venv the smoke already uses).

## Changed
- The reload notice of a browser editor says what is kept (`ReloadNoticeText(EditLayerState)`, `BaseNoticeText(EditLayerBaseState)` in `EditorHost.h`) instead of that nothing is. Adapt: nothing.
