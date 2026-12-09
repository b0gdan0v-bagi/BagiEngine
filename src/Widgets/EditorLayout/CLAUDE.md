# Editor layout

The layout widget and the editor's commands, hotkeys, settings and bars: `.claude/rules/widgets-module.md`, "Editor commands, hotkeys and settings" and "Bars". The processor and GPU readings of the status bar: `Hardware/CLAUDE.md`.

## Undo targets

`edit.undo` and `edit.redo` step one document, the target of `EditorUndoRegistry` (`EditorUndo.h`), so one chord never steps two histories. Whoever answers them asks the registry first.

- **Who claims** is the panel that was in focus last. The focus arriving (`FocusArrival`) at the Scene Editor or the Viewport gives the target to the scene, as does a content file dropped onto the viewport; arriving at the Config Editor gives it to its model (`IPanelModel::OnFocusGained`). A config asset window and a node file asset window that take edits claim it for themselves when they get the focus and give it back when hidden or closed (`src/Widgets/AssetInspector/CLAUDE.md`, "The config window", "The node file window").
- **Who keeps.** A window that holds no document with a history, a menu and the command palette leave the target, so a command picked there acts on the panel the user worked in.
- **The fallback** is the scene's target, built into the registry: another one gives the target back when its panel closes (`Release`) and when it dies (`~IUndoTarget`).
- **What shows the target:** the `Edit` menu (`MainMenuModel`) and the History panel (`HistoryPanelModel` over `config/panels/HistoryPanel.xml`). A view of its steps is made again only when `Revision()`, the history's `Version()`, `TakesSteps()` or the document's name moved.
- **A new document with a history** implements `IUndoTarget`, claims when its panel gets the focus, releases when the panel closes, and runs the two commands only while `IsTarget`.

## The editor in a browser

A web build with `BE_WITH_EDITOR` (preset `web-editor`) runs the same editor. `EditorHost.h` holds what differs: `GetEditorHost()` is `Browser` under Emscripten, and a desktop test sets it (`ScopedEditorHost`) **before** it makes panels, which ask once.

- **What is hidden** is one table in `EditorHost.cpp`: commands that need a process, a file watch or a file the user takes away (Generate, Export, File changes, the Profiler's Chrome trace, the viewport's picture), and Attach, since a page opens no control link. A second table holds what only a browser has (`editLayer.`: export and discard): a desktop host leaves it out of the menu, the palette and the hotkey rows alike. `IsEditorCommandAvailable` is asked by the interpreter (a button, a menu item and list menu items of such a command are not drawn), `AssetPanelWidget` (an asset whose `command` is unavailable stays closed and makes no model), the palette's filter, the hotkey rows of Preferences and `ProfilerPanelModel` (`traceFileSupported`, which shows the trace section). The command table stays whole, because shipped panel assets name those ids and the validator has to know them. A new command of that kind is a row of the host's table; a panel that cannot work in a browser needs its asset `command` there.
- **Preferences** has no "Open files with" (`PreferencesPanelView::externalEditorSupported`): a page starts no program.
- **The notice.** Once per page load (`GetReloadNotice`, so a mode switch does not repeat it) `EditorLayoutWidget` opens a modal whose text is `ReloadNoticeText(GetEditLayerState())` and logs it with `LOG_INFO`: the page's stderr stays empty. With the page's edit layer (`Persistent`) it says the changes are kept in this browser for this page and come back at a reload, that Export Changes downloads them and where to drop them; otherwise (`NotRemembered`, the desktop tests' browser host) that nothing is kept (it names no export: with a page that could not be named the export refuses, `web/edits.js`). **A newer deploy:** with `Persistent`, `ReadEditLayerBase()` decides which window it is: `Changed` or `Unknown` (the kept edits are from another build, or the page cannot tell) swaps the text for `BaseNoticeText` and adds the page's own line naming both builds under it, with the buttons Export Changes (the window stays open), Discard My Edits (closes it, the confirmation of the discard follows) and Keep Editing, and logs it with `LOG_WARNING`; `Same` and `None` keep the plain notice.
- **What is kept.** With the edit layer the content a Save writes goes into the page's folder in IndexedDB (`FileSystem/CLAUDE.md`, "Content overlay"); the editor's own files (preferences, hotkeys, layouts, `imgui.ini`) still live in the page's in-memory file system, and deleting or renaming an asset is refused. File > Export Changes (`editLayer.export`, browser only, no chord) runs at once: `ExportEditLayer()`, then a toast and a log line with the page's sentence; only saved files are in the zip (it names the build the edits were made on, the page's record), and a removal is not, because it cannot be made. File > Discard My Edits (`editLayer.discard`, same rules) asks first (`EditorLayoutWidget::DrawDiscardEditsModal`, which points to Export Changes), then `RequestEditLayerDiscard()`; a failed discard stays in the modal as "The discard failed: " and the page's `discardError` (`web/CLAUDE.md`, "Discard"); only the reason of a failed flush adds that the edits are gone from this page and return with a reload.

### Input

`EditorBrowserInput` is a member of the layout widget in the browser host, so it comes and goes with the editor and Game mode keeps the game's input as it was.

- **Shortcuts.** SDL's key handler lets a Cmd chord through to the browser while a text field has the keyboard (Cmd+S would open the browser's save dialog), so a capture-phase `keydown` listener calls `preventDefault` for Ctrl or Cmd with the keys of `EditorBrowserKeys` (the default hotkeys, not a rebound one). C, V and X are never taken: the clipboard's own handler needs the browser's gesture.
- **Mac.** ImGui is compiled without `__APPLE__`, so on a Mac page `ConfigMacOSXBehaviors` is set and Cmd works as the editor's `Ctrl`. A browser there tells no release of a key let go while Cmd is held, so the release of Cmd releases every other key in ImGui (the next press of the same chord would be lost). Ctrl+Shift+E and Ctrl+Shift+P are read from SDL and stay the physical Ctrl, as on a desktop Mac.
- **Clipboard.** ImGui's callbacks go to `CoreManager::GetClipboard()` through `BrowserClipboardBridge`. A browser read answers later, so the paste asks first and the bridge presses the chord again when the text is there; a refusal changes nothing in the field.
- **Limits.** Ctrl+W, T, N and Q (with or without Shift) belong to the browser and are refused as hotkeys (`IsBrowserKeptChord`); so do some Cmd chords of a Mac, which no page can take. A phone is not a target.
- **Left as on a desktop.** File > Quit ends the game and leaves the page stopped until a reload. The Profiler's notes name desktop presets.

## Whose folder

The order is in the contract of `EditorUserDirectory()` (`EditorSettings.h`). A run behind a window nobody sees is an agent's, a test's or a tool's: its saves would replace the person's window layouts and preferences, with nothing to show who did.

- **The caller needs to remember nothing.** `BAGI_EDITOR_DIR` is for a caller that wants to seed the folder or read it afterwards: the run's own folder starts empty and is removed at a clean exit (`RemoveEditorRunDirectory`), with the logs in it.
- **Never fall back to the person's folder.** When the run's folder cannot be made, nothing is stored.
- **A visible window is the person's,** also while an agent drives it (`--control`, `--manual-clock`).
- **A test that may reach the folder** replaces the person's one first (`SetEditorPersonDirectory`) and keeps it replaced for the whole case, so that a broken rule still writes nowhere real (`tests/BECore/EditorUserFolderTest.cpp`).
