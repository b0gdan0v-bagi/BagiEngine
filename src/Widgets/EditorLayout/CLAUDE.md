# Editor layout

The editor's commands, hotkeys, settings and bars: `.claude/rules/widgets-module.md`, "Editor commands, hotkeys and settings" and "Bars". The processor and GPU readings of the status bar: `Hardware/CLAUDE.md`. The top bar's search: `Find/CLAUDE.md`.

## Undo targets

`edit.undo` and `edit.redo` step one document, the target of `EditorUndoRegistry` (`EditorUndo.h`): whoever answers them asks it first, so one chord never steps two histories.

- **Who claims** is the panel that was in focus last. Focus arriving (`FocusArrival`) at the Scene Editor or the Viewport, or a content file dropped onto the viewport, gives it to the scene; at the sprites under a chosen file of Files, to the sprite editor's model, which a drag claims too (`src/Widgets/TextureEditor/CLAUDE.md`, "The detail"). An asset window or detail that takes edits claims it on focus and gives it back when hidden or closed (`src/Widgets/AssetInspector/CLAUDE.md`).
- **Who keeps.** A window without a document history, a menu and the command palette leave the target, so a command picked there acts on the panel the user worked in.
- **The fallback** is the scene's target: another one gives it back when its panel closes (`Release`) and when it dies (`~IUndoTarget`).
- **A new document with a history** implements `IUndoTarget`, claims on focus, releases when its panel closes and runs the two commands only while `IsTarget`; the `Edit` menu and the History panel then show it.
- **An app's document** (`src/Widgets/AppDocuments/CLAUDE.md`) is one: it claims when it opens. While it is the target, the chord of `scene.save` runs `document.save` (`DispatchEditorHotkeys`): a person presses it on what they edit. The menu's Save Scene stays the scene's.

## Leaving the editor

Every way a person leaves asks Save / Discard / Cancel (`EditorLeaveQuestion`) while `ShouldAskBeforeLeaving()` (`PageLeaveGuard.h`, the one check) is true.

- **The ways.** `file.quit`, `file.restart` and `mode.toggle` ask in `OnCommand`; the close button, the OS quit, a project opened from a program that has none and Ctrl+Shift+E come through the leave guard the layout widget sets (`mobile/CLAUDE.md`, "Lifecycle"); Android's Back through its Back guard. A new way out takes one of these.
- **A control call does not meet it:** `editor_command` has refused or been told `discard`, and a dialog would leave its client waiting. The exception is `project.new.create` with no argument: in a program with no project it may ask the person, because the row is refused over unsaved edits only with `here`. The call is answered all the same.
- **Text still being typed** is in no document until its field is left, and the close button, the OS quit and Ctrl+Shift+E do not leave it. So a way out that finds an edited field lets go of it and decides once it has committed (`HoldForTypedText`).
- **A quit nobody can answer passes** (a window no person sees, an app in the background), so a signal still ends a headless run.
- **In the Play run mode** no editor widget lives and the scene's unsaved edits go on, so the dying layout widget leaves a guard of `PageLeaveGuard.h` in its place. It holds a quit, brings the Editor mode back and the new widget asks, after a Stop when the scene is unsaved (no Save during a Play). A mode switch passes it, so Ctrl+Shift+E still switches.
- **Save** is `EditorDocuments::SaveAll`, and the action runs only when nothing stayed unsaved and no write dropped edits for a changed file (a saver says so by `ReportLost`, or the loss passes unseen). A panel that holds edits reports them as a document, or they are lost with no question.
- **Save All** (`file.saveAll`, the toolbar's Save) is the same save with no way out after it. A source marks a row `blocked` when its saver would refuse it for now (the scene while it plays or a program is attached; a scene left unsaved, which the tooltip and the toast name and say to open), so the button neither counts it nor promises it.
- **Over another popup** a modal is closed by its owner first (`DismissTopPopup`), so a new modal names a `closeCommand` or asks `TakeBackDismiss()`.

## The editor in a browser

The preset `web-editor` builds the same editor for the web. `EditorHost.h` holds what differs: a desktop test sets the `Browser` host (`ScopedEditorHost`) **before** it makes panels, which ask once.

- **What is hidden** is one table in `EditorHost.cpp` (what needs a process, a file watch or a file the user takes away); a second one holds what needs an edit layer (`editLayer.export`, `editLayer.discard`), off on a desktop. `IsEditorCommandAvailable` answers for both, and for what runs a Python tool, off wherever the tool is in no root of the program: Export (which stays on in a package of the editor that exports by itself, `src/Widgets/Export/CLAUDE.md`) and Generate's service and setup commands. The rest of Generate stays on a desktop whose build has sockets, which orders from "My GPU machine" with no script. An asset whose `command` is unavailable stays closed and makes no model. The answer is `FindEditorCommandUnavailableReason` returning nothing, and an agent is told the reason it returns, so a new hiding rule adds its sentence there. The command table stays whole, because the validator has to know the ids shipped panel assets name. So a new command of that kind, or the `command` of a panel that cannot work in a browser, is a row of the host's table.
- **The notice** is a modal once per page load, not per mode switch. Without the page's edit layer it names no export, which a page that could not be named refuses (`web/edits.js`). With the layer, edits from another build, or one the page cannot tell, offer Export Changes, Discard My Edits and Keep Editing.
- **What is kept.** With the edit layer, saved content goes into the page's folder in IndexedDB (`FileSystem/CLAUDE.md`, "Content overlay") and the editor's own files beside it ("Whose folder"; `imgui.ini` is written sooner than ImGui's delay, because a page is reloaded without a clean exit). Deleting or renaming an asset is refused. File > Export Changes zips the saved files only, without removals, which cannot be made, and names the build the edits were made on. File > Discard My Edits asks first; a failed discard stays in the modal with the page's error (`web/CLAUDE.md`, "Discard").
- **Leaving the page.** The layout widget installs `InstallPageLeaveGuard()` (`PageLeaveGuard.h`): at `beforeunload` the browser asks while the scene history or a document of `CoreManager::GetEditorDocuments()` is dirty, not after a confirmed Discard My Edits. The handler reads `CoreManager` and belongs to no widget, so it works in Play mode too. SDL listens to the same event and puts the app in the background, so a person who stays would get a frozen editor: **every** `beforeunload` schedules `AppLifecycle::EnterForeground()`. Never pass a null callback to Emscripten's setter: that removes SDL's handler too.

### Input

`EditorBrowserInput` is a member of the layout widget in the browser host, so Play mode keeps the app's input as it was.

- **Shortcuts.** SDL's key handler lets a Cmd chord through to the browser while a text field has the keyboard (Cmd+S would open the browser's save dialog), so a capture-phase `keydown` listener calls `preventDefault` for Ctrl or Cmd with the keys of `EditorBrowserKeys` (the default hotkeys, not a rebound one). C, V and X are never taken: the clipboard's handler needs the browser's gesture.
- **Mac.** ImGui is compiled without `__APPLE__`, so on a Mac page `ConfigMacOSXBehaviors` is set and Cmd works as the editor's `Ctrl`. A browser there reports no release of a key let go under Cmd, so releasing Cmd releases every other key in ImGui (else the next press of the same chord is lost). Ctrl+Shift+E and Ctrl+Shift+P are read from SDL and stay the physical Ctrl.
- **Clipboard.** ImGui's callbacks go to `CoreManager::GetClipboard()` through `BrowserClipboardBridge`. A browser read answers later, so the bridge presses the paste chord again when the text is there.
- **Limits.** Ctrl+W, T, N and Q (with or without Shift) and some Cmd chords of a Mac belong to the browser and are refused as hotkeys (`IsBrowserKeptChord`). `Auto` gives Desktop in a browser, so on a phone browser the person picks Phone. File > Quit leaves the page stopped until a reload.

## The editor in an APK

The preset `android-editor` (`cmake/CLAUDE.md`). The host is `Phone`, the build host on Android and iOS; a desktop test sets it like `Browser`.

- **What is hidden** is all a browser cannot do, plus a table of `EditorHost.cpp` for what only a phone cannot: `mode.toggle` (Play mode has no ImGui, so only a keyboard would lead back), `editLayer.export` (nothing hands a file out of the app's storage) and the plain editor's download. A row of the browser's table hides a command on both.
- **Back** is the layout widget's (`EditorBack.h`), because one press must not lose edits: the popup on top is closed by a handler, else unsaved documents or scene edits are asked about, else the app quits. The question is a guard (`AddBackGuard`), so a script played with unsaved edits hears `BackEvent` before it. **A modal is closed by its owner,** whose state says it is open: a new one asks `TakeBackDismiss()` inside its `BeginPopupModal`, a panel asset's popup names a `closeCommand`; else Back does nothing on it. Floating windows are no popups.
- **What is kept.** Saved content goes into an edit layer in the app's storage (`FileSystem/CLAUDE.md`, "Content overlay") beside the editor's own files ("Whose folder"), so both stay over a restart and an update, and go with an uninstall.
- **The notice and the discard** are the browser's with phone texts and no Export, once per start. Discard My Edits closes the app with no question about unsaved changes: what is loaded is the discarded content, and no reload replaces it.

## The Phone layout

One panel at a time under a bar of commands; the other `EditorLayoutKind` is Desktop.

- **The choice.** The preference `layout` is an `EditorLayoutChoice` (`Auto`, `Desktop`, `Phone`). `Auto` is what the product says in `EditorConfig.xml` (an app's file replaces the engine's, and so does a package's platform layer), and where that says `Auto` too, `Phone` on an Android or iOS build, `Desktop` elsewhere. A change waits for the next `ImGuiNewFrameEvent`, so no window is half in the old layout. The web smoke reads the start's log lines `Editor layout: <name>` and `Editor workspace: <name>`.
- **An arrangement of its own.** `EditorConfig::layoutFolder` keeps `panels.json`, `imgui.ini`, the named layouts and the last document apart from other products' (`EditorLayoutDirectory`).
- **The first start.** `EditorConfig::workspace` (default `Scene`) counts while the start is due (`PanelShell/CLAUDE.md`, "The dock shell"); a name nobody has is a warning and `Scene`. `Scene` and `Chat` give the start layout (the Viewport and the chat column, no panel), another preset or one of the app's ("Workspaces of an app") opens its panels. A product that is an agent's workbench says `Chat` (the packaged app of `--chat`) or `Agents` (Todo panel and Viewport); a browser offers neither.
- **One page.** `PhoneLayoutModel` (no ImGui) keeps the current page, not written to a file: a panel that turns open becomes it, and a closed page falls back to the Viewport. `PhonePanelTable` says what each panel is in Phone: `Shown`, `Simplified` (hides the blocks its asset marks `visible="!layout.phone"`) or `Hidden` (not listed, not drawn); a panel it lacks, an app's, is `Shown`.
- **The same assets in both layouts.** A docked panel asks `BeginPhonePage` before its `Begin`: only the current page is drawn, and the others' models, open flags and focus arrival go on as for a collapsed window. A floating window fills the area under the bar and keeps its close button. A command that would open a Hidden panel is refused with a toast, so no open flag stays that nobody sees. A new modal or popup sizes itself to the work area (`ConstrainNextPopup`, `PhonePopupWidth` and its siblings).
- **The desktop layout is kept aside** by `PanelDock` (`PanelShell/CLAUDE.md`, "The dock shell"). Saving a layout in Phone saves that desktop layout, or errors when there is none, never ImGui's tree of pages.
- **The bar** (`PhoneBarPanel.xml` over `PhoneBarModel`) replaces the toolbar and must fit a phone's width at the `Touch` sizes with no sideways scroll. `phone.open` (argument: a panel id) opens a panel and makes it the page; a Hidden or unknown id does nothing. An app with its own `WidgetsConfig.xml` adds the asset line before `EditorLayoutWidget`.

### Touch input

What a finger needs beyond a mouse is behind `io.MouseSource == TouchScreen`, so a touch laptop in Desktop has it too and a mouse is unchanged; only the sizes and the tooltip delay follow the `Touch` profile. `TouchGesture` (no ImGui) tells the gestures apart and `ImGuiTouchInput` applies them.

- **Gestures.** A drag scrolls the innermost window under the finger and lets a click-type item go with no click, unless the item keeps the drag (an edited slider, a scrollbar, a window move or resize, a text field). A long press is a right click, so every `BeginPopupContext*` opens as it is.
- **The viewport** keeps its own press (`ViewportTouchCamera`; in Play and under the Alt flip fingers go to the app): one finger pans, two pinch, and a **tap clicks at the release**, because a press that turns into a pan must not select. A press on a gizmo handle keeps its drag. While the Viewport is an app document's (`src/Widgets/AppDocuments/CLAUDE.md`, "The viewport tool") one finger is the tool's and pans nothing. `ImGuiTouchInput::KeepPress()` after the image's item stops the adapter from releasing it or scrolling a window under it.
- **Drag and drop does not start by touch** (a drag scrolls). A finger chooses a tree row on the release, a mouse on the press (`IsTreeRowChosen`, `ImGuiTheme.h`): use it in a new tree.

### Soft keyboard

Every layout (`ImGuiSoftKeyboard`, owned by `ImGuiWidget`). Its IME hook chains to the SDL backend's and starts, moves or stops `IMainWindow` text input once per change (`DecideTextInput`), never stopping it while an app's field holds the text focus. `IMainWindow::GetKeyboardInset()` shrinks the main viewport's work area, so pages, popups, palette and toasts follow with no change of theirs; the field's window scrolls to the field when it starts typing and when the inset changes, not every frame. In a browser a hidden `<input>` types into ImGui through `ImGuiWebTextSink` (`SDL/CLAUDE.md`).

- **Who answers the inset.** A browser, and the APK of an app with the editor from API 30: `BagiActivity` reads the keyboard's insets and takes `adjustNothing`, else the system pans the whole window, bar and all (it still does below API 30). A player's APK and a desktop answer 0.
- **Safe area.** Under the `Touch` sizes the same work area stays inside `GetSafeArea()`. A keyboard lies over the safe bottom, so the larger of the two counts, not their sum.
- **Little room.** A page keeps a least content height while a keyboard is up (`kKeyboardPageMinHeightInEm`), so what lies lower is still laid out and can be scrolled to: ImGui drops the typing of a field it lays out in no room. A popup is moved up, not only scrolled, and put back when the keyboard is gone, because ImGui keeps a popup's place.
- **A keyboard the person closes** (Android's Back) ends the field's typing: left active, its next move would open the keyboard again.

## Menus and categories

A command's category is the `CATEGORY` of the `BE_EDITOR_COMMAND(kName, "id", CATEGORY = X)` that declares its id (that of the panel its id prefix names); ids are declared no other way. A row in `InMenu(...)` is listed by the menu with the same `category` in `MainMenuPanel.xml`, after that menu's explicit (stateful) items (`Widgets/PanelAssets/CLAUDE.md`).

A new command is a marker and a row; a new panel with a toggle is a row `view.<name>` in `InMenu` and the same `category` on its asset. Buttons inside a panel (`inMenu` false) and the workspaces are in no menu.

**Get the editor** (`help.getEditor`, File > Get the editor to make an app...): offered only where `project.new` is not, and then in a browser or a sealed package (`IsEditorSealedPackage`), not in a developer's checkout. `EditorLayoutWidget` answers it, not `MainMenuModel`: two bars hold a model each, and the page would open twice. The address is `kPlainEditorPageUrl` (`EditorHost.h`).

## Workspaces of an app

An app adds workspaces in `config/EditorWorkspaces.xml`; the engine ships none. `WorkspaceCatalog` (no ImGui) holds both.

```xml
<root><workspaces>
    <item name="Lab" chat="false" leftWidth="0.2" centerBottomHeight="0.3">
        <panels><item panel="Experiment" slot="Left"/><item panel="Console" slot="CenterBottom" front="true"/></panels>
        <pins><item panel="Console"/></pins>
    </item>
</workspaces></root>
```

- **Shape.** `name`: a letter, then letters, digits and `_`, taken by no other workspace in any case. A panel may say `open` and `front`; the workspace `chat`, `rightWidth`, `leftWidth`, `centerBottomHeight`, `rightBottomHeight` (shares of the dock) and `<pins>`, the whole set in order. What is not said stays as the person has it.
- **Slot words.** `Left`, `Right`, `CenterBottom`, `Window`, `Center` for the Viewport. `LeftBottom`, or `Center` on another panel, is read as `CenterBottom` and `RightBottom` as `Right`, with a warning.
- **On screen** each has a row `Workspace: <name>` with the id `workspace.app.<name>` (palette, `editor_command`; no chord) and a toolbar button, drawn through the slot `appWorkspaces` of `MainToolbarPanel.xml` because their number is data: an app with its own copy of that asset adds the slot.
- **Where its panels stand,** what it closes and which problems are one log line: `PanelShell/CLAUDE.md`, "Workspaces of an app".
- The file is read when the editor starts and at a mode switch; there is no hot reload.

## The check for a newer release

- `config/ReleaseConfig.xml` (`<root url="..." build="..."/>`, `url` `https://` or `file://`), which only a package made for releases has, turns it on; `build`, optional, is the package's own build number, written by `tools/export`. A project's file is ignored. The address is asked once a run, when the main menu's model first updates, by `curl` as a child process.
- The answer is `{"version": "MAJOR.MINOR.PATCH", "url": "https://...", "build": <n>}`, `build` optional. When the answer and the package both name a build, only a higher one offers the link (`help.openRelease`), whatever the versions: the published builds of one engine version differ. Else a version above `kEngineVersion` does, so a hand-hosted file of two texts works. A failure is only a log line.
- `ReleaseCheck` belongs to the process, not to a model: two bars hold a model each and a mode switch makes them again.
- The macOS app can put that release in its own place (`help.updateApp`, `help.cancelUpdate`): `AppUpdate/CLAUDE.md`.

## Whose folder

`EditorUserDirectory()` (`EditorSettings.h`) states the order. A run behind a window nobody sees is an agent's, a test's or a tool's: its saves would silently replace the person's layouts and preferences.

- **The caller needs to remember nothing.** Only one that wants to seed the folder or read it afterwards sets `BAGI_EDITOR_DIR`: the run's own folder is removed at a clean exit, with its logs.
- **A browser page's person folder** is `WebEditorFilesDirectory()` (`web/CLAUDE.md`, "`edits.js`"): SDL's answer there is in memory.
- **Never fall back to the person's folder.** When the run's folder cannot be made, nothing is stored.
- **A visible window is the person's,** also while an agent drives it (`--control`, `--manual-clock`).
- **A test that may reach the folder** replaces the person's one first (`SetEditorPersonDirectory`) for the whole case, so that a broken rule writes nowhere real.
