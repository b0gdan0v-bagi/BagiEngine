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

- **What is hidden** is one table in `EditorHost.cpp`: commands that need a process, a file watch or a file the user takes away (Generate, Export, File changes, Shaders, Terminal, the Profiler's Chrome trace, the viewport's picture), and Attach, since a page opens no control link. A second table holds what only a browser has (`editLayer.`: export and discard): a desktop host leaves it out of the menu, the palette and the hotkey rows alike. A third rule is of a program without the script: Export and Generate Art need their Python tool below a content root, which a package lacks. `IsEditorCommandAvailable` is asked by the interpreter (a button, a menu item and list menu items of such a command are not drawn), `AssetPanelWidget` (an asset whose `command` is unavailable stays closed and makes no model), the palette's filter, the hotkey rows of Preferences and `ProfilerPanelModel` (`traceFileSupported`, which shows the trace section). The command table stays whole, because shipped panel assets name those ids and the validator has to know them. A new command of that kind is a row of the host's table; a panel that cannot work in a browser needs its asset `command` there.
- **Preferences** has no "Open files with" and no "Autostart MCP" (`externalEditorSupported`, `autostartMcpSupported`): a page starts no program and serves no socket.
- **The notice.** Once per page load (`GetReloadNotice`, so a mode switch does not repeat it) `EditorLayoutWidget` opens a modal whose text is `ReloadNoticeText(GetEditLayerState())` and logs it with `LOG_INFO`: the page's stderr stays empty. With the page's edit layer (`Persistent`) it says what is kept; otherwise (`NotRemembered`, the desktop tests' browser host) that nothing is, and it names no export, which a page that could not be named refuses (`web/edits.js`). **A newer deploy:** with `Persistent`, `ReadEditLayerBase()` decides which window it is: `Changed` or `Unknown` (the kept edits are from another build, or the page cannot tell) swaps the text for `BaseNoticeText` and adds the page's own line naming both builds under it, with the buttons Export Changes (the window stays open), Discard My Edits (closes it, the confirmation of the discard follows) and Keep Editing, and logs it with `LOG_WARNING`; `Same` and `None` keep the plain notice.
- **What is kept.** With the edit layer the content a Save writes goes into the page's folder in IndexedDB (`FileSystem/CLAUDE.md`, "Content overlay"); the editor's own files (preferences, hotkeys, workspaces, layouts, `imgui.ini`) go into the page's `editorDirectory` beside it ("Whose folder"; `imgui.ini` sooner than ImGui's delay, because a page is reloaded without a clean exit), and deleting or renaming an asset is refused. File > Export Changes (`editLayer.export`, browser only, no chord) runs at once: `ExportEditLayer()`, then a toast and a log line with the page's sentence; only saved files are in the zip, a removal cannot be made. File > Discard My Edits (`editLayer.discard`, same rules) asks first (`EditorLayoutWidget::DrawDiscardEditsModal`, which points to Export Changes), then `RequestEditLayerDiscard()`; a failed discard stays in the modal with the page's `discardError` (`web/CLAUDE.md`, "Discard").
- **Leaving the page.** The layout widget installs `InstallPageLeaveGuard()` (`PageLeaveGuard.h`): at `beforeunload` (close, Back, reload) the browser asks while `ShouldAskBeforeLeaving()`: the scene edit history is dirty or a document of `CoreManager::GetEditorDocuments()` is (what `editor_state` lists, `.claude/rules/control-editor-api.md`). The handler reads `CoreManager` and belongs to no widget, so it works in the Game mode after a switch. A confirmed Discard My Edits is not asked about twice. SDL listens to the same event and puts the app in the background (`SDL_EVENT_TERMINATING`): a person who stays would get a frozen editor, so **every** `beforeunload` schedules `AppLifecycle::EnterForeground()`. Never pass a null callback to Emscripten's setter: that removes SDL's handler too.

### Input

`EditorBrowserInput` is a member of the layout widget in the browser host, so it comes and goes with the editor and Game mode keeps the game's input as it was.

- **Shortcuts.** SDL's key handler lets a Cmd chord through to the browser while a text field has the keyboard, so a capture-phase `keydown` listener calls `preventDefault` for Ctrl or Cmd with the keys of `EditorBrowserKeys`. C, V and X are never taken: the clipboard's own handler needs the browser's gesture.
- **Mac.** ImGui is compiled without `__APPLE__`, so on a Mac page `ConfigMacOSXBehaviors` is set and Cmd works as the editor's `Ctrl`. A browser there tells no release of a key let go while Cmd is held, so the release of Cmd releases every other key in ImGui (the next press of the same chord would be lost).
- **Clipboard.** ImGui's callbacks go to `CoreManager::GetClipboard()` through `BrowserClipboardBridge`. A browser read answers later, so the paste asks first and the bridge presses the chord again when the text is there; a refusal changes nothing in the field.
- **Limits.** Ctrl+W, T, N and Q (with or without Shift) belong to the browser and are refused as hotkeys (`IsBrowserKeptChord`); so do some Cmd chords of a Mac, which no page can take. `Auto` gives Desktop in a browser (`Phone` is the default of Android and iOS builds only), so a phone browser chooses Phone itself (View > Layout, the bar, Preferences); what a finger does is "Touch input" of "The Phone layout".

## The Phone layout

One panel at a time under a bar of commands, for a phone-sized screen. The other `EditorLayoutKind`s are Desktop (dock space, menu bar, toolbar, status bar) and Chat (below).

- **The choice.** `EditorLayoutChoice` (`Auto`, `Desktop`, `Phone`, `Chat`) is the preference `layout`. `Auto` is what the product says in `EditorConfig.xml` (`EditorConfig`, read through `ReadEditorConfig()` by `EditorLayoutWidget` at start; `agentAutoConnect` is still accepted and ignored, and goes one merge later; a game's own file replaces the engine's, and so does a package's platform layer), and where that says `Auto` too, `DefaultEditorLayout()`: `Phone` on an Android or iOS build, `Desktop` elsewhere. The layout in force at start is logged (`Editor layout: <name>`, which the web smoke reads). `view.layoutAuto|layoutDesktop|layoutPhone|layoutChat` (View > Layout, the palette, the bar's last dropdown, Preferences > General) store it, and `EditorLayoutWidget` puts it in force at the next `ImGuiNewFrameEvent`, so no window is half in the old layout; `GetActiveEditorLayout()` is what the panels read each frame.
- **One page.** `PhoneLayoutModel` (no ImGui) keeps the current page, fed with the open panels from `EditorPanelRegistry` in every `Update`; a panel that turns open becomes the page, one frame after its flag turns, and a closed page falls back to the Viewport. The page is state of the process, not written to a file. `PhonePanelTable` is the one table of what a panel is in Phone: `Shown`, `Simplified` (drawn as `Shown`, minus the blocks its asset hides with `visible="!layout.phone"`: the global source `layout` of `EditorLayoutSource`, set with the layout; a host without it shows every block) or `Hidden` (not listed, not drawn); a panel it lacks, a game's, is `Shown`.
- **The same assets in both layouts.** A docked panel asks `BeginPhonePage` before its `Begin`: in Phone only the current page is drawn, over the area under the bar with no title bar, no docking and no saved settings; the others draw nothing, and their models, open flags and focus arrival go on as for a collapsed window. A floating asset window fills the same area while it is open and keeps its close button; a Hidden one is open but not drawn. A command that would open a Hidden panel is refused with a toast, so no open flag stays that nobody sees.
- **What each window is in Phone.**

  | Window | In Phone |
  |--------|----------|
  | docked panel | the current page only, no title bar |
  | floating asset, asset inspector window, "UI Findings", a game's panel | fills the area under the bar, keeps its title bar and close button (the way back to the page) |
  | modal (reload notice, discard confirmation, a game command's form, a Dialogs `PanelPopup`), command palette | at most the work area less `kPhonePopupMarginEm` (`ConstrainNextPopup`, `PhonePopupWidth`, `PhonePopupWrapPos`, `PhonePopupHeight`); a popup open while the display shrinks is not refitted |
  | toast | at most the work width |
- **Touch sizes.** `EditorLayoutWidget` sets `ImGuiSizeProfile::Touch` with the layout (`Pointer` in Desktop and when it dies); `ImGuiWidget` applies it before `NewFrame` (`widgets-module.md`, "Theme").
- **The desktop layout is kept aside.** On the switch to Phone `WorkspaceSwitcher` stores the ImGui layout and the open flags of the workspace once, then stores nothing and sets no ini file while Phone is in force, so `workspaces.json` and `imgui.ini` keep what Desktop wrote; the switch back applies it as a pending layout. Panels opened or closed in Phone are not carried back to Desktop. Saving a layout in Phone (`SaveCurrentLayoutAs`) saves that stored desktop layout, or answers an error when none is stored, never ImGui's merged tree of the pages.
- **The bar.** `PhoneBarPanel.xml` (a `Bar` over `PhoneBarModel`, with `MainToolbarModel` and `MainMenuModel` as sources of the same asset) replaces the menu bar and the toolbar: a panel list (every panel that is not Hidden, open or closed), the current title, Play / Stop, Pause and a `more` dropdown (Undo, Redo, the palette and the layout choice as three buttons) that fit 360 units at the `Touch` sizes with no sideways scroll; a pick in either dropdown closes it (`closePopup` of the cell). `phone.open` (argument: a panel id) opens a closed panel and makes it the page; a Hidden or unknown id does nothing. A game with its own `WidgetsConfig.xml` adds the asset line before `EditorLayoutWidget`.

### Touch input

What a finger needs beyond a mouse is behind `io.MouseSource == TouchScreen` (SDL turns the first finger into a mouse tagged `SDL_TOUCH_MOUSEID`), so a touch laptop in Desktop has it too and a mouse is unchanged; only the sizes and the tooltip delay follow the `Touch` profile. `TouchGesture` (no ImGui) tells the three gestures apart and `ImGuiTouchInput` (owned by `ImGuiWidget`, stepped right after `ImGui::NewFrame`) applies them.

| Gesture | What ImGui sees |
|---------|-----------------|
| tap | a click, as ImGui already makes it |
| drag past the threshold | scrolls the innermost window under the finger that can scroll, locked for the drag; a click-type item under the press (`Selectable`, tree row, `Button`) is let go with no click; an item that keeps the drag (a slider or drag that has edited, a scrollbar, a window move or resize, a text field) is not scrolled over |
| long press | a right click at the pointer, so every `BeginPopupContext*` opens as it is; the press is let go with no click |
| lift | the pointer leaves ImGui, so nothing stays hovered and no tooltip is stuck |
| held still (tooltip) | `IsItemHovered(ForTooltip)` turns true after the long-press time in `Touch`; a readout that follows the pointer shows while the finger is down |

**The viewport** keeps its own press (`ViewportTouchCamera`, pure, stepped by `ViewportWidget`; Edit target only, Play and the Alt flip pass fingers to the game): one finger pans, two fingers pinch about their midpoint, and a **tap clicks at the release** (a mouse clicks at the press: a press that turns into a pan must not select). No rubber band by touch; a press that began on a gizmo handle keeps its drag. `ImGuiTouchInput::KeepPress()` called after the image's item stops the adapter from releasing the item or scrolling a window under it; the second finger's place comes from `ViewportFingers` (SDL's finger events).

A drag on a row scrolls, so **drag and drop does not start by touch**; the context menu is the way. A tree row is chosen on the release by a finger (`IsTreeRowChosen`, `ImGuiTheme.h`), on the press by a mouse: a press chooses nothing until it is known not to be a scroll.

### Soft keyboard

Every layout (`ImGuiSoftKeyboard`, owned by `ImGuiWidget`). ImGui's IME hook (`Platform_SetImeDataFn`, the SDL backend's one runs second) gives a request of the field's line; `DecideTextInput` starts, moves or stops `IMainWindow` text input once per change and never stops it while a game's field holds the text focus. `IMainWindow::GetKeyboardInset()` (window units, 0 by default) shrinks the main viewport's work area through `Platform_GetWindowWorkAreaInsets`, so Phone pages, popups, palette and toasts follow with no change of theirs; a step then scrolls the field's window until the field is inside (when it starts typing and when the inset changes, not every frame). In a browser the page's hidden `<input>` types into ImGui through `ImGuiWebTextSink` (`SDLWebTextInput`, `SDL/CLAUDE.md`), and the inset is read from `visualViewport`.

## The Chat layout

The game's picture and the Agent Chat under a thin bar. It is paged like Phone (`IsPagedLayout`): no menu bar, toolbar, dock space or status bar, the desktop layout kept aside, and floating windows, popups and toasts as in "The Phone layout".

- **Places.** `SplitChatView` (`ChatViewLayout.h`, pure): the chat on the right of a wide display, under the game on a tall one. The shape is the display's, so a soft keyboard, which shrinks only the work area, never flips the layout.
- **Sizes** are `Touch` on a tall or phone-sized display, `Pointer` otherwise, checked between frames.
- **Its two panels** (`GetChatViewPanels`) are opened by the layout widget on the way in and get their earlier open flags back on the way out, so the desktop never sees them. A command that would open another docked panel is refused with a toast: a window that opens itself by a command asks `RefusePanelInLayout`.
- **Assets.** A block that Phone hides (`visible="!layout.phone"`) shows here; `layout.chat` is the term of this layout.
- **The bar** is `ChatBarPanel.xml` (`ChatBarModel`, `MainToolbarModel`): Play / Stop, Pause, Point (`viewport.inputMode`) and Open editor (`view.openEditor`: stores Phone in a tall window, Desktop otherwise).
- **The Viewport** shows the picture: no toolbar rows, grid, gizmo, rubber band or mode badge. It ignores the toolbar's preview choices (shape, safe area, overlays, forced view) but keeps its input mode; the selection outline, clicks and the camera stay.
- **The selection** is the Scene Editor's, which has no window here: it syncs and announces it undrawn, so a pick is outlined.

## What an agent may run

`EditorCommandAccess.h` (no ImGui) is the agent's view of the command table: `FindAgentRefusal(id)` says why a row is denied, `FindCommandArgument(id)` what its argument is, `GetCommandGroup(id)` its group (the id before the first dot).

- **A denylist, matched by id or, for an entry ending in a dot, by prefix.** A new row is allowed unless its id falls under an entry; an allowlist would hide every new row from the agent.
- **The commit that adds a row decides.** A row that ends the editor, issues or revokes a token, stops the server, starts a program or needs a native dialog goes into the list in the same commit.
- **Panels, the same way** (`PanelAccess.h`): `FindPanelRefusal` denies a panel whole when its open command is denied (derived) or its config name is in the engine's table, `FindBindingRefusal` one binding by `{panel, bind}`. The commit that adds a panel or a field that starts a program, issues a token, ends the server, names a path outside the project or picks a paid provider extends the table.
- **The two control methods** `editor_commands` and `editor_command` (`EditorCommandControl.h`) are registered by `EditorLayoutWidget` for its lifetime; shapes: `.claude/rules/control-editor-api.md`.
- **An argument entry** is only for a row that reads its argument (the doc comment of its id in `EditorCommands.h`); a row that takes its text from a panel's field (`stringTable.addKey`) has none.

## The check for a newer release

- `config/ReleaseConfig.xml` (`<root url="..."/>`, `https://` or `file://`), which only a package made for releases has, turns it on. The address is asked once a run, when the menu bar's model first updates, by `curl` as a child process; without the file nothing runs.
- The answer is `{"version": "MAJOR.MINOR.PATCH", "url": "https://..."}`. A version above `kEngineVersion` shows the menu Update available (`help.openRelease` opens the link), one toast and one log line; every failure is one log line.
- `ReleaseCheck` belongs to the process, not to a model: two bars hold a model each and a mode switch makes them again.

## Whose folder

The order is in the contract of `EditorUserDirectory()` (`EditorSettings.h`). A run behind a window nobody sees is an agent's, a test's or a tool's: its saves would replace the person's window layouts and preferences, with nothing to show who did.

- **The caller needs to remember nothing.** `BAGI_EDITOR_DIR` is for a caller that wants to seed the folder or read it afterwards: the run's own folder starts empty and is removed at a clean exit (`RemoveEditorRunDirectory`), with the logs in it.
- **A browser page's person folder** is `WebEditorFilesDirectory()` (`web/CLAUDE.md`, "`edits.js`"): SDL's answer there is in memory. It stands where the person's one does, so the two rules above it keep theirs.
- **Never fall back to the person's folder.** When the run's folder cannot be made, nothing is stored.
- **A visible window is the person's,** also while an agent drives it (`--control`, `--manual-clock`).
- **A test that may reach the folder** replaces the person's one first (`SetEditorPersonDirectory`) and keeps it replaced for the whole case, so that a broken rule still writes nowhere real (`tests/BECore/EditorUserFolderTest.cpp`).
