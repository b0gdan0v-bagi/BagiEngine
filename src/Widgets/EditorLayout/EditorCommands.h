#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIPreview.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventBase.h>
#include <Widgets/EditorLayout/KeyChord.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <cstdint>

namespace BECore {

    /// The folder of a command and of a panel: the main menu has one menu per category and the palette shows it beside the title
    CORE_ENUM(EditorCommandCategory, uint8_t,
              File,    ///< the project and the program: new, open, quit, the browser's edit layer
              Edit,    ///< undo, redo and the History panel
              Scene,   ///< the scene and what edits it: the Scene Editor, the Viewport, the Particle Editor
              Assets,  ///< content files: Files, the configs, the Sprite Library, the file editors, Generate Art
              App,     ///< running an app and looking inside it: Play, the App panel, Physics, Attach
              Agents,  ///< the chat windows, the Todo panel, MCP and Activity
              Build,   ///< exporting the app
              Tools,   ///< diagnostics: Console, Profiler, Pool Strings, Field Help
              View     ///< the editor itself: palette, preferences, layouts, workspaces
    )

    /**
     * @brief One command of the editor: what the editor's search lists and what a hotkey runs.
     *
     * The table (GetEditorCommands) is static, so it does not depend on which panels are alive (they die and are
     * re-created at a mode switch). A panel acts on the commands it owns by subscribing to EditorCommandEvent.
     */
    struct EditorCommand {
        PoolString id;  // "area.action", the key in hotkeys.json and in EditorCommandEvent
        /// Gathered by the generator from the `BE_EDITOR_COMMAND` marker of the id (GetGeneratedEditorCommands); an app's runtime rows say it in code
        EditorCommandCategory category;
        StringView title;  // shown in the search and in the hotkey table
        Optional<KeyChord> defaultChord;
        bool rebindable = true;  // false: the chord is fixed and not in the map's reach (mode.toggle)
        bool repeats = false;    // the hotkey fires again while the chord is held (play.step)
        /// A fixed chord that DispatchEditorHotkeys runs all the same, once no text field has the keyboard and no item is active (edit.undo)
        bool idleOnly = false;
        /// A menu whose category is this row's lists it by itself (the panel toggles and plain commands); the stateful items stay explicit in the menu asset
        bool inMenu = false;
        /// A second, fixed chord of the row: DispatchEditorHotkeys runs it while the hotkey map gives that chord to no command
        Optional<KeyChord> extraChord = std::nullopt;
        /// What an open edit group of the scene refuses of `editor_command` for this row. A row that saves, takes back, writes the scene, changes which
        /// scene is open, or takes in or removes a content file the scene reads sets it, or a client could do so under another's group; a person's button,
        /// menu and hotkey are no control call
        SceneGroupRule sceneGroup = SceneGroupRule::Nothing;
    };

    /// The display name of @p category (the palette's tag and the menu's title), a static text
    [[nodiscard]] StringView EditorCommandCategoryTitle(EditorCommandCategory category);

    /// The category named @p name (as `EditorCommandCategoryTitle` spells it), or none. Never interns: the name comes from a file
    [[nodiscard]] Optional<EditorCommandCategory> FindEditorCommandCategory(StringView name);

    /// Every command of the editor in the order the palette lists them when the query is empty
    [[nodiscard]] Span<const EditorCommand> GetEditorCommands();

    /// The command with @p id, or nullptr
    [[nodiscard]] const EditorCommand* FindEditorCommand(PoolString id);

    /// The command whose id reads @p id. Never interns: a panel asset names its commands in a file, and the validator asks with a name that may not exist
    [[nodiscard]] const EditorCommand* FindEditorCommand(StringView id);

    /// What meta_generator read from the `BE_EDITOR_COMMAND` marker of one id
    struct GeneratedEditorCommand {
        StringView id;
        EditorCommandCategory category;
    };

    /// Every `BE_EDITOR_COMMAND` of `EditorCommandIds`, in declaration order. Defined by the generator in `Generated/EditorCommands.gen.hpp`
    [[nodiscard]] Span<const GeneratedEditorCommand> GetGeneratedEditorCommands();

    /// What `project.new.create` does with the project for an agent: `here` replaces this editor by one on it, `only` makes it and opens nothing
    namespace ProjectCreateArgs {
        inline constexpr StringView kHere = "here";
        inline constexpr StringView kOnly = "only";
    }  // namespace ProjectCreateArgs

    /// Ids of the commands (a panel compares the id of an event with the ones it owns). Each is declared with `BE_EDITOR_COMMAND(kName, "id", CATEGORY = X)`:
    /// the generator gathers the category from the marker, so a constant declared any other way has none (check_editor_commands.py)
    namespace EditorCommandIds {
        BE_EDITOR_COMMAND(kFileQuit, "file.quit", CATEGORY = File);
        /// Saves every unsaved document `EditorDocuments::SaveAll` can; EditorLayoutWidget runs it and says in a toast what stayed unsaved. `scene.save` saves the
        /// scene alone
        BE_EDITOR_COMMAND(kFileSaveAll, "file.saveAll", CATEGORY = File);
        /// Starts the editor again, with the same project; EditorLayoutWidget runs it and the application does it (ApplicationEvents::EndEditorRequestEvent).
        /// No desktop menu has it: the palette and an agent do. A host that starts no program does not offer it (EditorHost.h)
        BE_EDITOR_COMMAND(kFileRestart, "file.restart", CATEGORY = File);
        /// Opens the "New app" dialog. NewAppPanelModel owns it and the dialog's buttons. `project.new.create` takes `here` or `only`
        /// (`ProjectCreateArgs`) and `project.new.chooseFolder` a folder; a person's button passes neither, and the dialog's checkbox and the
        /// system folder dialog decide. `create`, `chooseFolder` and `cancel` (also the popup's `closeCommand`) act on an open dialog. Only a program that ships project
        /// templates offers them (EditorHost.h)
        BE_EDITOR_COMMAND(kProjectNew, "project.new", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectNewCreate, "project.new.create", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectNewChooseFolder, "project.new.chooseFolder", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectNewCancel, "project.new.cancel", CATEGORY = File);
        /// With a folder in the argument opens its project in place of this editor (NewAppPanelModel, as is the window that says why it did
        /// not); with none opens the dialog of the projects (ProjectsPanelModel). `project.open.close` closes the popup of a refusal. Offered like `project.new`
        BE_EDITOR_COMMAND(kProjectOpen, "project.open", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectOpenClose, "project.open.close", CATEGORY = File);
        /// Opens or refreshes the dialog of the projects, and closes it. `project.lists.openLocal` starts the program on the folder in the
        /// argument (ProjectsPanelModel); `project.lists.folder` asks for a folder with the system dialog instead (NewAppPanelModel)
        BE_EDITOR_COMMAND(kProjectLists, "project.lists", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectListsClose, "project.lists.close", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectListsFolder, "project.lists.folder", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectListsOpenLocal, "project.lists.openLocal", CATEGORY = File);
        /// Of the sent projects (ProjectsPanelModel): `openBuild` downloads and opens the project named in the argument, `refresh` asks for
        /// the list again, `cancel` stops a download. `project.fetch` downloads the project of the argument and opens nothing. The two that
        /// download need `bagi-ci` (EditorHost.h)
        BE_EDITOR_COMMAND(kProjectListsOpenBuild, "project.lists.openBuild", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectListsRefresh, "project.lists.refresh", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectListsCancel, "project.lists.cancel", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectFetch, "project.fetch", CATEGORY = File);
        /// Opens the dialog that sends a project folder to the artifacts (SendProjectPanelModel): the folder of the argument, else the open
        /// project. `start`, `cancel` and `close` are the dialog's buttons. Opening and sending need `bagi-ci` (EditorHost.h)
        BE_EDITOR_COMMAND(kProjectSend, "project.send", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectSendStart, "project.send.start", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectSendCancel, "project.send.cancel", CATEGORY = File);
        BE_EDITOR_COMMAND(kProjectSendClose, "project.send.close", CATEGORY = File);
        /// Opens the page of the newer release in the browser. MainMenuModel owns it and does nothing while ReleaseCheck knows none
        BE_EDITOR_COMMAND(kHelpOpenRelease, "help.openRelease", CATEGORY = File);
        /// The next step of the program's own update, and the end of the one that runs (AppUpdate/CLAUDE.md). MainMenuModel owns both
        BE_EDITOR_COMMAND(kHelpUpdateApp, "help.updateApp", CATEGORY = File);
        BE_EDITOR_COMMAND(kHelpCancelUpdate, "help.cancelUpdate", CATEGORY = File);
        /// Opens the page of the plain editor's download (kPlainEditorPageUrl) in the browser; EditorLayoutWidget runs it. Only a packaged or browser editor that can make no project offers it
        /// (EditorHost.h)
        BE_EDITOR_COMMAND(kHelpGetEditor, "help.getEditor", CATEGORY = File);
        /// Drops the edits the page keeps and reloads it (EditLayer.h); EditorLayoutWidget asks first. Only a browser host offers it (EditorHost.h)
        BE_EDITOR_COMMAND(kEditLayerDiscard, "editLayer.discard", CATEGORY = File);
        /// Downloads the saved edits of the page as a package for tools/webedit/apply_edits.py (EditLayer.h); EditorLayoutWidget runs it and toasts the result. Only a browser host offers it
        BE_EDITOR_COMMAND(kEditLayerExport, "editLayer.export", CATEGORY = File);
        BE_EDITOR_COMMAND(kViewCommandPalette, "view.commandPalette", CATEGORY = View);
        /// Take back and repeat an edit of the undo target (EditorUndo.h): the scene's by SceneEditorWidget, nothing in remote mode; a config's by ConfigEditorPanelModel
        BE_EDITOR_COMMAND(kEditUndo, "edit.undo", CATEGORY = Edit);
        BE_EDITOR_COMMAND(kEditRedo, "edit.redo", CATEGORY = Edit);
        /// The documents of the app (Widgets/AppDocuments), all run by AppDocumentsModel: the Documents dialog and its close
        BE_EDITOR_COMMAND(kDocumentBrowse, "document.browse", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentBrowseClose, "document.browseClose", CATEGORY = File);
        /// A new document; the argument is its kind, its name is the dialog's name field
        BE_EDITOR_COMMAND(kDocumentNew, "document.new", CATEGORY = File);
        /// The argument is `kind/name`
        BE_EDITOR_COMMAND(kDocumentOpen, "document.open", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentSave, "document.save", CATEGORY = File);
        /// The answers to a save refused for a change on disk
        BE_EDITOR_COMMAND(kDocumentReload, "document.reload", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentSaveOverDisk, "document.saveOverDisk", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentSaveRefusedCancel, "document.saveRefusedCancel", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentClose, "document.close", CATEGORY = File);
        /// The answers to the question about unsaved changes
        BE_EDITOR_COMMAND(kDocumentUnsavedSave, "document.unsavedSave", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentUnsavedDiscard, "document.unsavedDiscard", CATEGORY = File);
        BE_EDITOR_COMMAND(kDocumentUnsavedCancel, "document.unsavedCancel", CATEGORY = File);
        /// Opens again the panels of the open document that were closed; AppDocumentPanelsWidget runs it
        BE_EDITOR_COMMAND(kDocumentShowPanels, "document.showPanels", CATEGORY = File);
        BE_EDITOR_COMMAND(kViewPreferences, "view.preferences", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewResetLayout, "view.resetLayout", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewSaveLayout, "view.saveLayout", CATEGORY = View);
        /// Choose the layout of the editor's windows (EditorLayoutKind.h): follow the build, the desktop dock space, or one panel at a time. EditorLayoutWidget stores the
        /// choice in the preferences and applies it in its next Update. No default chord; every host offers them
        BE_EDITOR_COMMAND(kViewLayoutAuto, "view.layoutAuto", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewLayoutDesktop, "view.layoutDesktop", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewLayoutPhone, "view.layoutPhone", CATEGORY = View);
        /// Shows the panel the argument names (its id) as the page of the Phone layout, opening it when it is closed; nothing for a Hidden or unknown id. PhoneBarModel owns it
        BE_EDITOR_COMMAND(kPhoneOpen, "phone.open", CATEGORY = View);
        /// Send a panel of the dock to the column on the left or on the right, under the viewport or into a window of its own, and keep its tab in the rail or drop it; the argument
        /// is the panel's id. EditorLayoutWidget runs them; a paged layout has none of those places
        BE_EDITOR_COMMAND(kViewMovePanelLeft, "view.movePanelLeft", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewMovePanelBottom, "view.movePanelBottom", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewMovePanelWindow, "view.movePanelWindow", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewMovePanelRight, "view.movePanelRight", CATEGORY = View);
        /// Opens "All", the popup with every panel of the dock (PanelShell/PanelAll.h). EditorLayoutWidget runs it; a paged layout has none
        BE_EDITOR_COMMAND(kViewAllPanels, "view.allPanels", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewPinPanel, "view.pinPanel", CATEGORY = View);
        BE_EDITOR_COMMAND(kViewUnpinPanel, "view.unpinPanel", CATEGORY = View);
        /// Each applies one workspace (WorkspaceCatalog.h)
        BE_EDITOR_COMMAND(kWorkspaceScene, "workspace.scene", CATEGORY = View);
        BE_EDITOR_COMMAND(kWorkspaceUI, "workspace.ui", CATEGORY = View);
        BE_EDITOR_COMMAND(kWorkspaceAnimation, "workspace.animation", CATEGORY = View);
        BE_EDITOR_COMMAND(kWorkspaceProfiling, "workspace.profiling", CATEGORY = View);
        BE_EDITOR_COMMAND(kWorkspaceAgents, "workspace.agents", CATEGORY = View);
        BE_EDITOR_COMMAND(kWorkspaceChat, "workspace.chat", CATEGORY = View);
        BE_EDITOR_COMMAND(kSceneSave, "scene.save", CATEGORY = Scene);
        /// The inspector's Add Component button: `SceneEditorWidget` asks for the Add Component dialog of the selected node (a locked one gets none)
        BE_EDITOR_COMMAND(kSceneEditorAddComponent, "sceneEditor.addComponent", CATEGORY = Scene);
        /// New Node File of the primary selected node (`SceneEditorWidget`, not rebindable, no chord): the argument is the ref of the new node file (`nodes/Hud`), and the node is
        /// replaced at once by an instance of it; without one the "New Node File" dialog opens for the node
        BE_EDITOR_COMMAND(kSceneEditorNewNodeFile, "sceneEditor.newNodeFile", CATEGORY = Scene);
        /// Places a node file as a node at the top of the active scene (`SceneEditorWidget`, not rebindable, no chord): the argument is the ref of the file (`nodes/Hud`)
        BE_EDITOR_COMMAND(kSceneEditorAddNodeFile, "sceneEditor.addNodeFile", CATEGORY = Scene);
        /// Selects and reveals the node the argument names by its path (`SceneNodePath.h`): the door of an agent to a node, as a row of the search is a person's
        BE_EDITOR_COMMAND(kSceneEditorSelectNode, "sceneEditor.selectNode", CATEGORY = Scene);
        /// The `commitCommand` of the inspector's name field: `SceneEditorPanelModel` renames the node with what was typed
        BE_EDITOR_COMMAND(kSceneEditorRenameNode, "sceneEditor.renameNode", CATEGORY = Scene);
        /// Loads the active scene from SceneConfig on disk again and drops its unsaved changes (`SceneEditorWidget`): the way out after the file changed outside
        BE_EDITOR_COMMAND(kSceneEditorReloadFromDisk, "sceneEditor.reloadFromDisk", CATEGORY = Scene);
        /// Saves the active scene over what SceneConfig on disk holds of it (`SceneEditorWidget`); the other scenes of the file are read first and kept
        BE_EDITOR_COMMAND(kSceneEditorSaveOverDisk, "sceneEditor.saveOverDisk", CATEGORY = Scene);
        /// Steps through the primary selections of the Scene Editor: `SceneEditorWidget` selects and reveals the node (SelectionHistory)
        BE_EDITOR_COMMAND(kSceneEditorSelectionBack, "sceneEditor.selectionBack", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneEditorSelectionForward, "sceneEditor.selectionForward", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kConfigSave, "config.save", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kTextureSave, "texture.save", CATEGORY = Assets);
        /// Play / Stop of the main toolbar: requests a Play of the PlaySession while the scenes are edited and a Stop while the game runs
        BE_EDITOR_COMMAND(kPlayPlay, "play.play", CATEGORY = App);
        /// Pauses or resumes the game through the engine's PlayPause (the same state as the toolbar's Pause button and the control API)
        BE_EDITOR_COMMAND(kPlayPause, "play.pause", CATEGORY = App);
        /// One stepped frame while the game is paused; repeats while its hotkey is held
        BE_EDITOR_COMMAND(kPlayStep, "play.step", CATEGORY = App);
        /// The speed of the running game (argument: the number of game seconds per real second); the toolbar's speed buttons
        BE_EDITOR_COMMAND(kPlayTimeScale, "play.timeScale", CATEGORY = App);
        /// Empties the store of `bagi.store` and deletes its file, so that the next Play starts as a first launch does
        BE_EDITOR_COMMAND(kPlayClearSaves, "play.clearSaves", CATEGORY = App);
        /// Writes the moment of the running app to a state dump; the argument is the path (EditorPlayCommands.h)
        BE_EDITOR_COMMAND(kPlaySaveState, "play.saveState", CATEGORY = App);
        /// Loads a state dump over the running app; the argument is the path
        BE_EDITOR_COMMAND(kPlayLoadState, "play.loadState", CATEGORY = App);
        /// Flips what a press in the viewport is for, "Clicks: App" (`ViewportInputMode::Play`, the game gets it) or "Clicks: Editor" (`Edit`). ViewportToolbarModel owns the action.
        BE_EDITOR_COMMAND(kViewportInputMode, "viewport.inputMode", CATEGORY = Scene);
        /// The gizmo tool, the World / Local space of the gizmo and the snap switches (ViewportToolbarModel owns them), and the camera frame of the viewport (ViewportWidget). No default chord:
        /// a bare letter is refused as a hotkey, the keys W / E / R / C / X / F are read by the viewport itself while it has the keys
        BE_EDITOR_COMMAND(kViewportToolTranslate, "viewport.tool.translate", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kViewportToolRotate, "viewport.tool.rotate", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kViewportToolScale, "viewport.tool.scale", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kViewportToolCollider, "viewport.tool.collider", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kViewportGizmoSpace, "viewport.gizmoSpace", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kViewportSnap, "viewport.snap", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kViewportFrameSelected, "viewport.frameSelected", CATEGORY = Scene);
        /// The Reset button of the viewport's toolbar: the editor camera back to the whole image. ViewportWidget owns the camera, so it runs the command
        BE_EDITOR_COMMAND(kViewportCameraReset, "viewport.cameraReset", CATEGORY = Scene);
        /// Saves the viewport's image as a PNG file (ViewportCapture.h). ViewportWidget runs it, with the picture of its next scene pass
        BE_EDITOR_COMMAND(kViewportCapture, "viewport.capture", CATEGORY = Scene);
        /// The "Preview: ..." button of the viewport's toolbar: ends the preview of a quality level. ViewportToolbarModel owns the action
        BE_EDITOR_COMMAND(kViewportPreviewOff, "viewport.previewOff", CATEGORY = Scene);
        /// Switches Play and Editor. Application reads Ctrl+Shift+E from the raw SDL event (RunMode.h), before ImGui, so
        /// this command is fixed: the map lists it, the palette runs it through WidgetManager::RequestToggle().
        BE_EDITOR_COMMAND(kModeToggle, "mode.toggle", CATEGORY = View);
        /// Shows and hides the Profiler panel. Fixed like mode.toggle: ProfilerPanelModel reads Ctrl+Shift+P from the raw SDL event
        /// (Profiler/ProfilerToggle.h) and sends this command, which the asset's `command` turns into the open flag
        BE_EDITOR_COMMAND(kViewProfiler, "view.profiler", CATEGORY = Tools);
        /// The Profiler panel's buttons (config/panels/ProfilerPanel.xml names them). ProfilerPanelModel owns them and runs them only while its panel is open;
        /// trace takes the literal argument record, restart, stop, write or writeFrames and does nothing for any other text, the rest take none
        BE_EDITOR_COMMAND(kProfilerTrace, "profiler.trace", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kProfilerSpikeLive, "profiler.spikeLive", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kProfilerSpikeClear, "profiler.spikeClear", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kProfilerResetZoneAllocs, "profiler.resetZoneAllocs", CATEGORY = Tools);
        /// Shows and hides the Console panel (the log). The asset's `command` (config/panels/ConsolePanel.xml) owns the action
        BE_EDITOR_COMMAND(kViewConsole, "view.console", CATEGORY = Tools);
        /// The Console panel's buttons (config/panels/ConsolePanel.xml names them). ConsolePanelModel owns them and runs them only while its panel is open; all but showClient take no argument
        BE_EDITOR_COMMAND(kConsolePause, "console.pause", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kConsoleClear, "console.clear", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kConsoleClearOutput, "console.clearOutput", CATEGORY = Tools);
        /// Argument: a control client's name. Filters the Console to the `Agent` category and that client's journal lines; ShowConsoleOnClient (Widgets/Console) opens the panel and sends it
        BE_EDITOR_COMMAND(kConsoleShowClient, "console.showClient", CATEGORY = Tools);
        /// The chat windows (programs in pseudo-terminals, one dock window per chat: config/panels/TerminalChatPanel.xml). The `terminal.*` rows are the window's
        /// buttons and popups: the window's own TerminalChatModel runs them (a window has no "active chat", the bus cannot say which one clicked), and none takes an
        /// argument but `startChat`. `closeConfirm` / `closeCancel` answer the popup that asks first while the program runs. `insertNode`, `insertAsset` and
        /// `insertContext` paste the selected node's path, the selected asset's path or the editor context into the program (bracketed only when it asked, never an
        /// Enter) and give the screen the keyboard; `detach` takes off what
        /// would go with the next message
        BE_EDITOR_COMMAND(kTerminalCloseConfirm, "terminal.closeConfirm", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalCloseCancel, "terminal.closeCancel", CATEGORY = Agents);
        /// The chat's client: `showCalls` opens the Console on its journal lines, `revertTab` takes back the newest steps under its name (`TerminalRevert.h`)
        BE_EDITOR_COMMAND(kTerminalShowCalls, "terminal.showCalls", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalRevertTab, "terminal.revertTab", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalInsertNode, "terminal.insertNode", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalInsertAsset, "terminal.insertAsset", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalInsertContext, "terminal.insertContext", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalDetach, "terminal.detach", CATEGORY = Agents);
        /// The chat's context to the Todo panel: emits TodoNewEntryRequestEvent with the chat's title and program (no argument); the Todo panel is never created or opened from here
        BE_EDITOR_COMMAND(kTerminalFileTodo, "terminal.fileTodo", CATEGORY = Agents);
        /// `begin` starts the chat's program with the MCP: it asks the editor's MCP server to start when it does not listen, and also starts an ended program again.
        /// A begin the server has not answered yet is tried again for `kMcpStartWaitFrames` frames, then a toast says it did not start
        BE_EDITOR_COMMAND(kTerminalBegin, "terminal.begin", CATEGORY = Agents);
        /// Shows or hides the chat column; hidden chats go on running
        BE_EDITOR_COMMAND(kViewAgent, "view.agent", CATEGORY = Agents);
        /// Opens the "New chat" dialog (config/panels/NewChatPanel.xml); `startChat` (argument: a launcher's key, the dialog's table cell) makes the chat, `newChatCancel` closes the dialog
        BE_EDITOR_COMMAND(kTerminalNewChat, "terminal.newChat", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalStartChat, "terminal.startChat", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTerminalNewChatCancel, "terminal.newChatCancel", CATEGORY = Agents);
        /// Shows and hides the MCP panel (the server, its token holders and the setup text per agent): the `command` of config/panels/McpConnectPanel.xml
        BE_EDITOR_COMMAND(kViewMcpConnect, "view.mcpConnect", CATEGORY = Agents);
        /// The MCP panel's buttons (config/panels/McpConnectPanel.xml names them). McpConnectPanelModel owns them and runs them only while its panel is open; none is rebindable.
        /// `revoke` and `showCalls` take a client's name as the argument
        BE_EDITOR_COMMAND(kMcpConnectStart, "mcpConnect.start", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kMcpConnectStop, "mcpConnect.stop", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kMcpConnectCopySetup, "mcpConnect.copySetup", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kMcpConnectRevoke, "mcpConnect.revoke", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kMcpConnectShowCalls, "mcpConnect.showCalls", CATEGORY = Agents);
        /// Shows and hides the App panel (the active game's state, actions, fields and methods): the `command` of config/panels/AppPanel.xml
        BE_EDITOR_COMMAND(kViewApp, "view.app", CATEGORY = App);
        /// Shows and hides the Generate panel (art generation): the `command` of config/panels/GeneratePanel.xml
        BE_EDITOR_COMMAND(kViewGenerate, "view.generate", CATEGORY = Assets);
        /// The Generate panel's buttons (config/panels/GeneratePanel.xml names them). ArtGenPanelModel owns them and runs them only while its panel is open.
        /// Each takes a literal argument that names the action (ArtGenPanelArgs in ArtGenPanelModel.h) and does nothing for any other text, except listen
        /// (play or stop the picked sound as Accept would write it) and saveAsOpened (the open command of the Save-as dropdown, which carries none and fills the
        /// name from the form). The literals: service `start` (the control API first when it is off, the bridge once it listens), `disconnect`; setup `plan`,
        /// `install`, `start`, `stop`, `cancel`, `dismiss`; preset `new`, `duplicate`, `save`, `saveAs`, `revert`, `resetSize`, `acceptDefaults`, `takeSlot`,
        /// `removeReference`; reference `useFile`, `clear`, `useSprite`, `useShape`; run `generate`, `cancel`; accept `image`, `sound`, `model`
        BE_EDITOR_COMMAND(kArtGenService, "artgen.service", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenSetup, "artgen.setup", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenPreset, "artgen.preset", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenSaveAsOpened, "artgen.saveAsOpened", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenReference, "artgen.reference", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenRun, "artgen.run", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenAccept, "artgen.accept", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenListen, "artgen.listen", CATEGORY = Assets);
        /// Sign in to and out of "My GPU machine" in the Generate panel: the address comes from its field, the token from the clipboard. Both are the person's (EditorCommandAccess)
        BE_EDITOR_COMMAND(kArtGenPasteToken, "artgen.pasteToken", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtGenSignOut, "artgen.signOut", CATEGORY = Assets);
        /// Shows and hides the Art Inbox panel: the `command` of config/panels/ArtInboxPanel.xml
        BE_EDITOR_COMMAND(kViewArtInbox, "view.artInbox", CATEGORY = Assets);
        /// The Art Inbox panel's buttons: ArtInboxPanelModel runs them only while its panel is open. The argument of `select` is the id of an order,
        /// of `get` the id of a remote one; the others act on the picked order or variant
        BE_EDITOR_COMMAND(kArtInboxRefresh, "artInbox.refresh", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxSelect, "artInbox.select", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxGet, "artInbox.get", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxChoose, "artInbox.choose", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxReject, "artInbox.reject", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxUnmark, "artInbox.unmark", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxRejectOrder, "artInbox.rejectOrder", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxListen, "artInbox.listen", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtInboxAccept, "artInbox.accept", CATEGORY = Assets);
        /// Shows and hides the Art Sources panel: the `command` of config/panels/ArtSourcesPanel.xml
        BE_EDITOR_COMMAND(kViewArtSources, "view.artSources", CATEGORY = Assets);
        /// The Art Sources panel's buttons: ArtSourcesPanelModel runs them only while its panel is open. The argument of `use` is the id of a source
        BE_EDITOR_COMMAND(kArtSourcesRefresh, "artSources.refresh", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kArtSourcesUse, "artSources.use", CATEGORY = Assets);
        /// Show and hide the always-present panels; each panel owns its command. No default chord
        BE_EDITOR_COMMAND(kViewSceneEditor, "view.sceneEditor", CATEGORY = Scene);
        /// Shows Files with its chip Configs; `AssetBrowserPanelModel` takes it also while the panel is closed. No default chord, in no menu
        BE_EDITOR_COMMAND(kViewConfigEditor, "view.configEditor", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kViewFileChanges, "view.fileChanges", CATEGORY = Assets);
        /// Shows Files at the sprite library's file, or with its chip Sprites while there is none; `AssetBrowserPanelModel` takes it, as view.configEditor
        BE_EDITOR_COMMAND(kViewSpriteLibrary, "view.spriteLibrary", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kViewViewport, "view.viewport", CATEGORY = Scene);
        /// Show and hide the Shaders panel (the `command` of its asset), and the open button of its rows: the argument is the row's `location`, and
        /// ShadersPanelModel runs it only while its panel is open
        BE_EDITOR_COMMAND(kViewShaders, "view.shaders", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kShadersOpen, "shaders.open", CATEGORY = Assets);
        /// Shows and hides the Attach panel (editing a running game): the `command` of config/panels/AttachPanel.xml
        BE_EDITOR_COMMAND(kViewAttach, "view.attach", CATEGORY = App);
        /// The Attach panel's buttons (config/panels/AttachPanel.xml names them). AttachPanelModel owns them and runs them only while its panel is open; none takes an argument.
        /// attach is also the address field's `submitCommand`
        BE_EDITOR_COMMAND(kRemoteAttach, "remote.attach", CATEGORY = App);
        BE_EDITOR_COMMAND(kRemoteDetach, "remote.detach", CATEGORY = App);
        /// Show and hide the Asset Browser (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewAssetBrowser, "view.assetBrowser", CATEGORY = Assets);
        /// The File changes panel's buttons (config/panels/FileChangesPanel.xml names them). FileChangesPanelModel owns them and runs them only while its panel is open;
        /// fileChanges.apply takes the virtual path of a pending row as the argument and does nothing without one
        BE_EDITOR_COMMAND(kFileChangesRescan, "fileChanges.rescan", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kFileChangesApplyAll, "fileChanges.applyAll", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kFileChangesApply, "fileChanges.apply", CATEGORY = Assets);
        /// Shows and hides the Todo panel (the `command` of config/panels/TodoPanel.xml); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewTodo, "view.todo", CATEGORY = Agents);
        /// The Todo panel's buttons. TodoPanelModel owns them and runs them only while its panel is open. sendNow, edit and discard take the id of a pending
        /// entry as the argument and do nothing for one that is not there; the others take none. `edit` copies a refused entry into the form and leaves it in the list;
        /// `send` then replaces it by the edited one, and `clearForm` or discarding that row ends the edit
        BE_EDITOR_COMMAND(kTodoSend, "todo.send", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoSendNow, "todo.sendNow", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoEdit, "todo.edit", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoDiscard, "todo.discard", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoRefresh, "todo.refresh", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoClearForm, "todo.clearForm", CATEGORY = Agents);
        /// Sign in from the tab: signIn takes the sign-in of todo.py when there is one, else starts the device code flow for the store address in the field,
        /// signInCancel ends a flow that runs. Both are TodoPanelModel's and take no argument
        BE_EDITOR_COMMAND(kTodoSignIn, "todo.signIn", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoSignInCancel, "todo.signInCancel", CATEGORY = Agents);
        /// The Todo panel's Entries tab. TodoEntriesModel owns them and runs them only while its panel is open. select takes the id of an entry of the list and does
        /// nothing for another; the others take none. The tab's refresh button is `todo.refresh`, which TodoPanelModel answers
        BE_EDITOR_COMMAND(kTodoEntriesSelect, "todo.entries.select", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoEntriesClearFilters, "todo.entries.clearFilters", CATEGORY = Agents);
        BE_EDITOR_COMMAND(kTodoEntriesOpenDashboard, "todo.entries.openDashboard", CATEGORY = Agents);
        /// Acts on the selected entry, takes no argument: emits TodoStartAgentRequestEvent, which the chat widget answers with a new chat window
        BE_EDITOR_COMMAND(kTodoEntriesStartAgent, "todo.entries.startAgent", CATEGORY = Agents);
        /// The Todo panel's Workers tab. TodoWorkersModel runs it only while its panel is open: it reads the workers again at once (never two reads at the same
        /// time) and takes no argument. The tab is read-only; nothing here pauses, stops or queues a worker
        BE_EDITOR_COMMAND(kTodoWorkersRefresh, "todo.workers.refresh", CATEGORY = Agents);
        /// The Asset Browser's Rescan button: AssetBrowserPanelModel lists the content files again, only while its panel is open
        BE_EDITOR_COMMAND(kAssetBrowserRescan, "assetBrowser.rescan", CATEGORY = Assets);
        /// Delete and rename of the selected asset: the first two open the dialog that names its users. `make` opens the popup of a new picture or sound. Confirm does what
        /// the open dialog asks, cancel closes it (AssetBrowserPanelModel, only while its panel is open)
        BE_EDITOR_COMMAND(kAssetBrowserDelete, "assetBrowser.delete", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserRename, "assetBrowser.rename", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserMake, "assetBrowser.make", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserConfirm, "assetBrowser.confirm", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserCancel, "assetBrowser.cancel", CATEGORY = Assets);
        /// The Asset Browser's tree (AssetBrowserPanelModel, only while its panel is open). reveal takes the virtual path of a listed file or folder, filter the
        /// name of an AssetTypeFilter; anything else changes nothing and the panel says so. toggleGrid does nothing unless the filter is Texture. closeFile deselects, as the
        /// close button of the chosen file does
        BE_EDITOR_COMMAND(kAssetBrowserReveal, "assetBrowser.reveal", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserFilter, "assetBrowser.filter", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserCollapseAll, "assetBrowser.collapseAll", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserToggleGrid, "assetBrowser.toggleGrid", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kAssetBrowserCloseFile, "assetBrowser.closeFile", CATEGORY = Assets);
        /// Show and hide the Export window (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewExport, "view.export", CATEGORY = Build);
        /// The Export window's buttons. ExportPanelModel owns them and runs them only while its panel is open. openFolder and run take the platform of one
        /// package of the last run (empty: the first that can) and do nothing before an export succeeded; run of a web package serves it until stop;
        /// check lists the missing and unused assets; upload sends the named package (empty: every one) to the artifacts, holding it when the project was
        /// saved since, and uploadAnyway sends what is held
        BE_EDITOR_COMMAND(kExportStart, "export.start", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportCancel, "export.cancel", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportOpenFolder, "export.openFolder", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportRun, "export.run", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportStop, "export.stop", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportCheck, "export.check", CATEGORY = Build);
        /// Opens the artifacts page the last send named, when it is a web address
        BE_EDITOR_COMMAND(kExportOpenPage, "export.openPage", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportUpload, "export.upload", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportUploadAnyway, "export.uploadAnyway", CATEGORY = Build);
        /// The Export window's Device section; runOnDevice takes a serial, else the only ready device
        BE_EDITOR_COMMAND(kExportListDevices, "export.listDevices", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportRunOnDevice, "export.runOnDevice", CATEGORY = Build);
        BE_EDITOR_COMMAND(kExportOpenScreenshot, "export.openScreenshot", CATEGORY = Build);
        /// Show and hide the Activity panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewActivity, "view.activity", CATEGORY = Agents);
        /// The Activity panel's Clear button: ActivityPanelModel empties the control journal, only while its panel is open
        BE_EDITOR_COMMAND(kActivityClear, "activity.clear", CATEGORY = Agents);
        /// The button of a row of the Activity panel: ActivityPanelModel selects the node the argument names (its runtime id), only while its panel is open
        BE_EDITOR_COMMAND(kActivitySelectNode, "activity.selectNode", CATEGORY = Agents);
        /// Show and hide the History panel (the `command` of its asset; the Edit menu has the item); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewHistory, "view.history", CATEGORY = Edit);
        /// The button of a row of the History panel: HistoryPanelModel takes the undo target to the position the argument names, only while its panel is open
        BE_EDITOR_COMMAND(kHistoryJump, "history.jump", CATEGORY = Edit);
        /// The Project files tab of the History panel, which HistoryPanelModel runs the same way. restore asks about the point the argument names and
        /// lists what would change; restoreConfirm then restores all of it, restoreFile the one file of that list the argument names, restoreCancel nothing
        BE_EDITOR_COMMAND(kHistoryRestore, "history.restore", CATEGORY = Edit);
        BE_EDITOR_COMMAND(kHistoryRestoreFile, "history.restoreFile", CATEGORY = Edit);
        BE_EDITOR_COMMAND(kHistoryRestoreConfirm, "history.restoreConfirm", CATEGORY = Edit);
        BE_EDITOR_COMMAND(kHistoryRestoreCancel, "history.restoreCancel", CATEGORY = Edit);
        /// Show and hide the Physics panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewPhysics, "view.physics", CATEGORY = App);
        /// The buttons of the Physics panel: PhysicsPanelModel pauses and resumes the physics, and asks for one step of it, only while its panel is open
        BE_EDITOR_COMMAND(kPhysicsPause, "physics.pause", CATEGORY = App);
        BE_EDITOR_COMMAND(kPhysicsStep, "physics.step", CATEGORY = App);
        /// Show and hide the Scenarios panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewScenarios, "view.scenarios", CATEGORY = App);
        /// The buttons of the Scenarios panel: ScenariosPanelModel runs the scenario the argument names or every one, ends the run, records a scenario and ends the recording, only while its panel is
        /// open
        BE_EDITOR_COMMAND(kScenarioRun, "scenario.run", CATEGORY = App);
        BE_EDITOR_COMMAND(kScenarioRunAll, "scenario.runAll", CATEGORY = App);
        BE_EDITOR_COMMAND(kScenarioStop, "scenario.stop", CATEGORY = App);
        BE_EDITOR_COMMAND(kScenarioRecord, "scenario.record", CATEGORY = App);
        BE_EDITOR_COMMAND(kScenarioStopRecording, "scenario.stopRecording", CATEGORY = App);
        /// Show and hide the Particle Editor panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewParticleEditor, "view.particleEditor", CATEGORY = Scene);
        /// The buttons of the Particle Editor: ParticleEditorModel pauses or resumes the preview of the selected emitter, restarts it and bursts it, only
        /// while its panel is open
        BE_EDITOR_COMMAND(kParticlesPause, "particles.pause", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kParticlesRestart, "particles.restart", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kParticlesBurst, "particles.burst", CATEGORY = Scene);
        /// The Presets section: apply the preset the argument names to the selected emitter as one step of the history, and save its effect under the panel's name
        BE_EDITOR_COMMAND(kParticlesApplyPreset, "particles.applyPreset", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kParticlesSavePreset, "particles.savePreset", CATEGORY = Scene);
        /// Show and hide the Field Help panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewFieldHelp, "view.fieldHelp", CATEGORY = Tools);
        /// The Field Help panel's rows and buttons. FieldHelpPanelModel owns them and runs them only while its panel is open; select takes the name of a
        /// field of the chosen class as the argument
        BE_EDITOR_COMMAND(kFieldHelpSelect, "fieldHelp.select", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kFieldHelpSave, "fieldHelp.save", CATEGORY = Tools);
        BE_EDITOR_COMMAND(kFieldHelpRevert, "fieldHelp.revert", CATEGORY = Tools);
        /// Show and hide the String Table panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewStringTable, "view.stringTable", CATEGORY = Assets);
        /// The String Table panel's buttons. StringTablePanelModel owns them and runs them only while its panel is open; select takes a key as the
        /// argument, addKey and renameKey take the name from the panel's field
        BE_EDITOR_COMMAND(kStringTableSelect, "stringTable.select", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableSave, "stringTable.save", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableRevert, "stringTable.revert", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableAddKey, "stringTable.addKey", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableRenameKey, "stringTable.renameKey", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableDeleteKey, "stringTable.deleteKey", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableDeleteConfirm, "stringTable.deleteConfirm", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableDeleteCancel, "stringTable.deleteCancel", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kStringTableMakePlural, "stringTable.makePlural", CATEGORY = Assets);
        /// Show and hide the Sheet panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewSheet, "view.sheet", CATEGORY = Assets);
        /// The Sheet panel's rows and buttons. SheetPanelModel owns them and runs them only while its panel is open; select takes the name of a sheet as
        /// the argument, fill the path of a report template, the rest take none
        BE_EDITOR_COMMAND(kSheetSelect, "sheet.select", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSheetEdit, "sheet.edit", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSheetCopyLatex, "sheet.copyLatex", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSheetExportLatex, "sheet.exportLatex", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSheetFill, "sheet.fill", CATEGORY = Assets);
        /// Show and hide the Theme Editor panel (the `command` of its asset); hidden at start, no default chord
        BE_EDITOR_COMMAND(kViewThemeEditor, "view.themeEditor", CATEGORY = Assets);
        /// The Theme Editor panel's buttons. ThemeEditorPanelModel owns them and runs them only while its panel is open; duplicate takes the name from the panel's field,
        /// setColor takes a token and a colour in any text form of `UIText::ParseColor` ("panel #223344") as the argument
        BE_EDITOR_COMMAND(kThemeEditorSave, "themeEditor.save", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kThemeEditorRevert, "themeEditor.revert", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kThemeEditorDuplicate, "themeEditor.duplicate", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kThemeEditorSetColor, "themeEditor.setColor", CATEGORY = Assets);
        /// The App panel's buttons (config/panels/AppPanel.xml names them). AppPanelAssetModel owns them and runs them only while its panel is open;
        /// perform and call take the index of a row of the actions or the methods as the argument, copyState and reset take none
        BE_EDITOR_COMMAND(kAppPanelReset, "appPanel.reset", CATEGORY = App);
        BE_EDITOR_COMMAND(kAppPanelPerform, "appPanel.perform", CATEGORY = App);
        BE_EDITOR_COMMAND(kAppPanelCall, "appPanel.call", CATEGORY = App);
        BE_EDITOR_COMMAND(kAppPanelCopyState, "appPanel.copyState", CATEGORY = App);
        /// The commands of the configs, which `ConfigEditorPanelModel` runs whatever is open (its host is a dialog host, config/panels/ConfigEditorPanel.xml); select
        /// takes the name of a loaded config as the argument, shows its file in Files and does nothing for any other text, the rest take none
        BE_EDITOR_COMMAND(kConfigEditorSelect, "configEditor.select", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kConfigEditorReload, "configEditor.reload", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kConfigEditorReloadDiscard, "configEditor.reloadDiscard", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kConfigEditorReloadCancel, "configEditor.reloadCancel", CATEGORY = Assets);
        /// Writes over a config file that changed on disk, after a save of it was refused for that; whoever claims `config.save` takes it
        BE_EDITOR_COMMAND(kConfigEditorSaveOverDisk, "configEditor.saveOverDisk", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kConfigEditorSaveRefusedCancel, "configEditor.saveRefusedCancel", CATEGORY = Assets);
        /// The sprite library's buttons and fields (config/panels/SpriteLibraryPanel.xml names them). SpriteLibraryPanelModel owns them; its asset is a `Bar`,
        /// so it runs them always. Only select takes an argument, a sprite's name. rename is the name field's `commitCommand`, dropAccept and dropCancel the buttons of the "Add sprite" dialog,
        /// sliceFindIslands and sliceAdd the buttons of the Slice sheet section, atlasName the group field's `commitCommand`, pack and unpack the buttons of the
        /// Atlas section; `texture.save` is not one of them (the model takes it while closed too)
        BE_EDITOR_COMMAND(kSpriteLibraryRename, "spriteLibrary.rename", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibrarySelect, "spriteLibrary.select", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryRescan, "spriteLibrary.rescan", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryAdd, "spriteLibrary.add", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryDelete, "spriteLibrary.delete", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryDropAccept, "spriteLibrary.dropAccept", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryDropCancel, "spriteLibrary.dropCancel", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibrarySliceFindIslands, "spriteLibrary.sliceFindIslands", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibrarySliceAdd, "spriteLibrary.sliceAdd", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryAtlasName, "spriteLibrary.atlasName", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryPack, "spriteLibrary.pack", CATEGORY = Assets);
        BE_EDITOR_COMMAND(kSpriteLibraryUnpack, "spriteLibrary.unpack", CATEGORY = Assets);
        /// Reads TextureLibrary.xml from disk again and drops the unsaved sprite edits: a way out after the file changed outside
        BE_EDITOR_COMMAND(kSpriteLibraryReloadLibrary, "spriteLibrary.reloadLibrary", CATEGORY = Assets);
        /// Saves the sprite library over what its file holds now; only after a save that was refused for a changed file
        BE_EDITOR_COMMAND(kSpriteLibrarySaveOverDisk, "spriteLibrary.saveOverDisk", CATEGORY = Assets);
        /// The Preferences window's "save now": the `commitCommand` of its controls (config/panels/PreferencesPanel.xml). PreferencesPanelModel owns it and runs it
        /// only while its panel is open; it takes no argument
        BE_EDITOR_COMMAND(kPreferencesCommit, "preferences.commit", CATEGORY = View);
        /// The Preferences window's Hotkeys tab (config/panels/PreferencesPanel.xml names them). PreferencesPanelModel owns them and runs them only while its panel
        /// is open; rebind, clear and reset take the id of a command of the table as the argument and ignore an unknown or fixed one, the rest take none.
        /// rebind also takes `<command id> <chord>` (the chord as ParseKeyChord reads it), which assigns with no key press: a conflict is the dialog's Conflict stage, what
        /// cannot be done is the message of the tab. cancelRebind is also the `closeCommand` of the Rebind Shortcut popup
        BE_EDITOR_COMMAND(kPreferencesRebind, "preferences.rebind", CATEGORY = View);
        BE_EDITOR_COMMAND(kPreferencesClear, "preferences.clear", CATEGORY = View);
        BE_EDITOR_COMMAND(kPreferencesReset, "preferences.reset", CATEGORY = View);
        BE_EDITOR_COMMAND(kPreferencesResetAll, "preferences.resetAll", CATEGORY = View);
        BE_EDITOR_COMMAND(kPreferencesSwap, "preferences.swap", CATEGORY = View);
        BE_EDITOR_COMMAND(kPreferencesCancelRebind, "preferences.cancelRebind", CATEGORY = View);
        /// The Save Layout dialog (config/panels/EditorDialogsPanel.xml names them). EditorDialogsModel owns them and `view.saveLayout` opens it; none takes an argument.
        /// save is both the Save and the Overwrite button, enter the name field's `submitCommand` (saves a new name only), cancel also the popup's `closeCommand`
        BE_EDITOR_COMMAND(kLayoutsSaveDialogSave, "layouts.saveDialog.save", CATEGORY = View);
        BE_EDITOR_COMMAND(kLayoutsSaveDialogEnter, "layouts.saveDialog.enter", CATEGORY = View);
        BE_EDITOR_COMMAND(kLayoutsSaveDialogCancel, "layouts.saveDialog.cancel", CATEGORY = View);
        /// The Scene Editor's Add Node and Add Component dialogs (config/panels/SceneDialogsPanel.xml names them). SceneDialogsModel owns them. addNode is the OK button
        /// and the name field's `submitCommand`, addComponent takes the class name of a row as the argument and does nothing for an unknown one, cancel is both buttons
        /// and both popups' `closeCommand`
        BE_EDITOR_COMMAND(kSceneDialogsAddNode, "sceneDialogs.addNode", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneDialogsAddComponent, "sceneDialogs.addComponent", CATEGORY = Scene);
        /// The OK button of the "New Node File" dialog (the same file names it): SceneDialogsModel makes the file of the node the dialog was opened for and takes no argument
        BE_EDITOR_COMMAND(kSceneDialogsNewNodeFile, "sceneDialogs.newNodeFile", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneDialogsCancel, "sceneDialogs.cancel", CATEGORY = Scene);
        /// Opens the list of the scene switcher (config/panels/ScenesPanel.xml); ScenesPanelModel owns it
        BE_EDITOR_COMMAND(kViewScenes, "view.scenes", CATEGORY = Scene);
        /// The scene switcher (config/panels/ScenesPanel.xml names them). ScenesPanelModel owns them; the asset is a bar, so they run with the list closed. listOpened is the
        /// list's `openCommand` (the rows are made again). new makes a scene named by the argument, else by the list's name field, and opens it; open takes the name of a
        /// loaded scene as the argument. The question that opens for a scene with unsaved changes is answered by openSave, openDiscard and openCancel (also the popup's
        /// `closeCommand`), which take no argument
        BE_EDITOR_COMMAND(kSceneListOpened, "scene.listOpened", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneNew, "scene.new", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneOpen, "scene.open", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneOpenSave, "scene.openSave", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneOpenDiscard, "scene.openDiscard", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneOpenCancel, "scene.openCancel", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneDelete, "scene.delete", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneDeleteConfirm, "scene.deleteConfirm", CATEGORY = Scene);
        BE_EDITOR_COMMAND(kSceneDeleteCancel, "scene.deleteCancel", CATEGORY = Scene);
        /// The Layouts and Delete Layout menus of the main menu (config/panels/MainMenuPanel.xml names them). MainMenuModel owns them. menuOpened is the menus' `openCommand`
        /// (the folder is read again); load and delete take the name of a saved layout as the argument and do nothing for an empty or unknown one
        BE_EDITOR_COMMAND(kLayoutsMenuOpened, "layouts.menuOpened", CATEGORY = View);
        BE_EDITOR_COMMAND(kLayoutsLoad, "layouts.load", CATEGORY = View);
        BE_EDITOR_COMMAND(kLayoutsDelete, "layouts.delete", CATEGORY = View);
        /// Shows and hides the Pool Strings panel: the `command` of config/panels/PoolStringsPanel.xml
        BE_EDITOR_COMMAND(kViewPoolStrings, "view.poolStrings", CATEGORY = Tools);
        /// A button of the Pool Strings panel. PoolStringsPanelModel owns it and runs it only while its panel is open; it takes no argument
        BE_EDITOR_COMMAND(kPoolStringsRefresh, "poolStrings.refresh", CATEGORY = Tools);
        /// The Clear button of the Pool Strings panel's records, owned like `poolStrings.refresh`; it takes no argument
        BE_EDITOR_COMMAND(kPoolStringsClearRecords, "poolStrings.clearRecords", CATEGORY = Tools);
    }  // namespace EditorCommandIds

    /// A command was asked for, by the palette, a menu item or a hotkey. Emitted, not enqueued: it runs inside a frame.
    /// A button of an asset panel passes a value of its row as the argument (a String: it is read from a file, so no pool entry);
    /// the palette, a menu item and a hotkey leave it empty.
    struct EditorCommandEvent : public EventBase<EditorCommandEvent> {
        BE_EVENT(EditorCommandEvent)
        BE_REFLECT_FIELD PoolString commandId;
        BE_REFLECT_FIELD String argument;

        EditorCommandEvent() = default;
        explicit EditorCommandEvent(PoolString id) : commandId(id) {}
        EditorCommandEvent(PoolString id, String commandArgument) : commandId(id), argument(std::move(commandArgument)) {}
    };

    /// The preferences that other panels read changed (or the editor just started): sent by EditorLayoutWidget, which owns the
    /// settings, so a panel never reads the files itself. Emitted on the first frame of the widget, so a panel that subscribes in
    /// Initialize gets the stored values too.
    struct EditorPreferencesChangedEvent : public EventBase<EditorPreferencesChangedEvent> {
        BE_EVENT(EditorPreferencesChangedEvent)
        BE_REFLECT_FIELD bool viewportGrid = false;
        BE_REFLECT_FIELD int32_t viewportGridStep = 0;
        BE_REFLECT_FIELD PreviewSettings preview;
        BE_REFLECT_FIELD ViewportInputMode viewportInputMode = ViewportInputMode::Play;
        BE_REFLECT_FIELD String externalEditor;
        BE_REFLECT_FIELD Vector<String> consoleHistory;
        BE_REFLECT_FIELD Vector<String> recentFiles;

        EditorPreferencesChangedEvent() = default;
        EditorPreferencesChangedEvent(bool grid, int32_t step, const PreviewSettings& previewSettings, ViewportInputMode inputMode, String editor, Vector<String> history, Vector<String> recent = {})
            : viewportGrid(grid), viewportGridStep(step), preview(previewSettings), viewportInputMode(inputMode), externalEditor(std::move(editor)), consoleHistory(std::move(history)),
              recentFiles(std::move(recent)) {}

        /// The viewport preview choice carried by the event
        [[nodiscard]] PreviewSettings GetPreview() const {
            return preview;
        }
    };

    /// The viewport's preview choice (size, rotation, safe area, overlays) changed: sent by ViewportToolbarModel only on a real change (never every
    /// frame, and not for what it just applied from EditorPreferencesChangedEvent). EditorLayoutWidget stores and saves it and does not
    /// answer with another EditorPreferencesChangedEvent.
    struct ViewportPreviewChangedEvent : public EventBase<ViewportPreviewChangedEvent> {
        BE_EVENT(ViewportPreviewChangedEvent)
        BE_REFLECT_FIELD PreviewSettings preview;

        ViewportPreviewChangedEvent() = default;
        explicit ViewportPreviewChangedEvent(const PreviewSettings& previewSettings) : preview(previewSettings) {}

        [[nodiscard]] PreviewSettings GetPreview() const {
            return preview;
        }
    };

    /// The viewport's input mode changed (the toolbar toggle or the command): sent by ViewportToolbarModel only on a real change, not for what it
    /// just applied from EditorPreferencesChangedEvent. EditorLayoutWidget stores and saves it and does not answer with another
    /// EditorPreferencesChangedEvent.
    struct ViewportInputModeChangedEvent : public EventBase<ViewportInputModeChangedEvent> {
        BE_EVENT(ViewportInputModeChangedEvent)
        BE_REFLECT_FIELD ViewportInputMode mode = ViewportInputMode::Play;

        ViewportInputModeChangedEvent() = default;
        explicit ViewportInputModeChangedEvent(ViewportInputMode inputMode) : mode(inputMode) {}
    };

    /// The Console ran a command line that parsed: sent by the Console's command line slot. EditorLayoutWidget keeps it in the saved history and does not
    /// answer with an EditorPreferencesChangedEvent (the Console already holds its own history).
    struct ConsoleCommandSubmittedEvent : public EventBase<ConsoleCommandSubmittedEvent> {
        BE_EVENT(ConsoleCommandSubmittedEvent)
        BE_REFLECT_FIELD String command;

        ConsoleCommandSubmittedEvent() = default;
        explicit ConsoleCommandSubmittedEvent(String text) : command(std::move(text)) {}
    };

    /// The files chosen last in the Asset Browser changed, newest first: sent by AssetBrowserPanelModel. EditorLayoutWidget keeps them in the preferences
    /// and does not answer with an EditorPreferencesChangedEvent (the model already holds them).
    struct RecentFilesChangedEvent : public EventBase<RecentFilesChangedEvent> {
        BE_EVENT(RecentFilesChangedEvent)
        BE_REFLECT_FIELD Vector<String> paths;

        RecentFilesChangedEvent() = default;
        explicit RecentFilesChangedEvent(Vector<String> files) : paths(std::move(files)) {}
    };

}  // namespace BECore
