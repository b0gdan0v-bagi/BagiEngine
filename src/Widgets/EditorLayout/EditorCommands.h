#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIPreview.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventBase.h>
#include <Widgets/EditorLayout/KeyChord.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <cstdint>

namespace BECore {

    /// The folder of a command and of a panel: the menu bar has one menu per category and the palette shows it beside the title
    CORE_ENUM(EditorCommandCategory, uint8_t,
              File,    ///< the project and the program: new, open, quit, the browser's edit layer
              Edit,    ///< undo, redo and the History panel
              Scene,   ///< the scene and what edits it: the Scene Editor, the Viewport, the Particle Editor
              Assets,  ///< content files: the Asset Browser, the Config Editor, the Sprite Library, the file editors, Generate Art
              Game,    ///< running a game and looking inside it: Play, the Game panel, Physics, Attach
              Agents,  ///< the chat windows, the Todo panel, MCP and Activity
              Build,   ///< exporting the game
              Tools,   ///< diagnostics: Console, Profiler, Pool Strings, Field Help
              View     ///< the editor itself: palette, preferences, layouts, workspaces
    )

    /**
     * @brief One command of the editor: what the command palette lists and what a hotkey runs.
     *
     * The table (GetEditorCommands) is static, so it does not depend on which panels are alive (they die and are
     * re-created at a mode switch). A panel acts on the commands it owns by subscribing to EditorCommandEvent.
     */
    struct EditorCommand {
        PoolString id;  // "area.action", the key in hotkeys.json and in EditorCommandEvent
        /// Positional and without a default, so a row of the table that names none does not compile
        EditorCommandCategory category;
        StringView title;  // shown in the palette and in the hotkey table
        Optional<KeyChord> defaultChord;
        bool rebindable = true;  // false: the chord is fixed and not in the map's reach (mode.toggle)
        bool repeats = false;    // the hotkey fires again while the chord is held (game.step)
        /// A fixed chord that DispatchEditorHotkeys runs all the same, once no text field has the keyboard and no item is active (edit.undo)
        bool idleOnly = false;
        /// A menu whose category is this row's lists it by itself (the panel toggles and plain commands); the stateful items stay explicit in the menu asset
        bool inMenu = false;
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

    /// Ids of the commands (a panel compares the id of an event with the ones it owns)
    namespace EditorCommandIds {
        inline constexpr auto kFileQuit = "file.quit"_intern;
        /// Opens the "New game" dialog. NewGamePanelModel owns it and the dialog's buttons; none takes an argument. Only a program that ships project
        /// templates offers them (EditorHost.h)
        inline constexpr auto kProjectNew = "project.new"_intern;
        inline constexpr auto kProjectNewCreate = "project.new.create"_intern;
        inline constexpr auto kProjectNewChooseFolder = "project.new.chooseFolder"_intern;
        inline constexpr auto kProjectNewCancel = "project.new.cancel"_intern;
        /// Asks for the folder of a project and starts the program on it, and closes the window that says why it did not. NewGamePanelModel
        /// owns both, offered like `project.new`
        inline constexpr auto kProjectOpen = "project.open"_intern;
        inline constexpr auto kProjectOpenClose = "project.open.close"_intern;
        /// Opens the page of the newer release in the browser. MainMenuModel owns it and does nothing while ReleaseCheck knows none
        inline constexpr auto kHelpOpenRelease = "help.openRelease"_intern;
        /// Drops the edits the page keeps and reloads it (EditLayer.h); EditorLayoutWidget asks first. Only a browser host offers it (EditorHost.h)
        inline constexpr auto kEditLayerDiscard = "editLayer.discard"_intern;
        /// Downloads the saved edits of the page as a package for tools/webedit/apply_edits.py (EditLayer.h); EditorLayoutWidget runs it and toasts the result. Only a browser host offers it
        inline constexpr auto kEditLayerExport = "editLayer.export"_intern;
        inline constexpr auto kViewCommandPalette = "view.commandPalette"_intern;
        /// Take back and repeat an edit of the undo target (EditorUndo.h): the scene's by SceneEditorWidget, nothing in remote mode; a config's by ConfigEditorPanelModel
        inline constexpr auto kEditUndo = "edit.undo"_intern;
        inline constexpr auto kEditRedo = "edit.redo"_intern;
        inline constexpr auto kViewPreferences = "view.preferences"_intern;
        inline constexpr auto kViewResetLayout = "view.resetLayout"_intern;
        inline constexpr auto kViewSaveLayout = "view.saveLayout"_intern;
        /// Choose the layout of the editor's windows (EditorLayoutKind.h): follow the build, the desktop dock space, or one panel at a time. EditorLayoutWidget stores the
        /// choice in the preferences and applies it in its next Update. No default chord; every host offers them
        inline constexpr auto kViewLayoutAuto = "view.layoutAuto"_intern;
        inline constexpr auto kViewLayoutDesktop = "view.layoutDesktop"_intern;
        inline constexpr auto kViewLayoutPhone = "view.layoutPhone"_intern;
        /// Shows the panel the argument names (its id) as the page of the Phone layout, opening it when it is closed; nothing for a Hidden or unknown id. PhoneBarModel owns it
        inline constexpr auto kPhoneOpen = "phone.open"_intern;
        /// Each shows one workspace (Workspaces.h)
        inline constexpr auto kWorkspaceScene = "workspace.scene"_intern;
        inline constexpr auto kWorkspaceUI = "workspace.ui"_intern;
        inline constexpr auto kWorkspaceAnimation = "workspace.animation"_intern;
        inline constexpr auto kWorkspaceProfiling = "workspace.profiling"_intern;
        inline constexpr auto kWorkspaceAgents = "workspace.agents"_intern;
        inline constexpr auto kWorkspaceChat = "workspace.chat"_intern;
        inline constexpr auto kSceneSave = "scene.save"_intern;
        /// The inspector's Add Component button: `SceneEditorWidget` asks for the Add Component dialog of the selected node (a locked one gets none)
        inline constexpr auto kSceneEditorAddComponent = "sceneEditor.addComponent"_intern;
        /// The `commitCommand` of the inspector's name field: `SceneEditorPanelModel` renames the node with what was typed
        inline constexpr auto kSceneEditorRenameNode = "sceneEditor.renameNode"_intern;
        /// Steps through the primary selections of the Scene Editor: `SceneEditorWidget` selects and reveals the node (SelectionHistory)
        inline constexpr auto kSceneEditorSelectionBack = "sceneEditor.selectionBack"_intern;
        inline constexpr auto kSceneEditorSelectionForward = "sceneEditor.selectionForward"_intern;
        inline constexpr auto kConfigSave = "config.save"_intern;
        inline constexpr auto kTextureSave = "texture.save"_intern;
        /// Play / Stop of the main toolbar: requests a Play of the PlaySession while the scenes are edited and a Stop while the game runs
        inline constexpr auto kGamePlay = "game.play"_intern;
        /// Pauses or resumes the game through the engine's GamePause (the same state as the toolbar's Pause button and the control API)
        inline constexpr auto kGamePause = "game.pause"_intern;
        /// One stepped frame while the game is paused; repeats while its hotkey is held
        inline constexpr auto kGameStep = "game.step"_intern;
        /// The speed of the running game (argument: the number of game seconds per real second); the toolbar's speed buttons
        inline constexpr auto kGameTimeScale = "game.timeScale"_intern;
        /// Flips what a press in the viewport is for, Play (the game gets it) or Edit (the editor does). ViewportToolbarModel owns the action.
        inline constexpr auto kViewportInputMode = "viewport.inputMode"_intern;
        /// The gizmo tool, the World / Local space of the gizmo and the snap switches (ViewportToolbarModel owns them), and the camera frame of the viewport (ViewportWidget). No default chord:
        /// a bare letter is refused as a hotkey, the keys W / E / R / C / X / F are read by the viewport itself while it has the keys
        inline constexpr auto kViewportToolTranslate = "viewport.tool.translate"_intern;
        inline constexpr auto kViewportToolRotate = "viewport.tool.rotate"_intern;
        inline constexpr auto kViewportToolScale = "viewport.tool.scale"_intern;
        inline constexpr auto kViewportToolCollider = "viewport.tool.collider"_intern;
        inline constexpr auto kViewportGizmoSpace = "viewport.gizmoSpace"_intern;
        inline constexpr auto kViewportSnap = "viewport.snap"_intern;
        inline constexpr auto kViewportFrameSelected = "viewport.frameSelected"_intern;
        /// The Reset button of the viewport's toolbar: the editor camera back to the whole image. ViewportWidget owns the camera, so it runs the command
        inline constexpr auto kViewportCameraReset = "viewport.cameraReset"_intern;
        /// Saves the viewport's image as a PNG file (ViewportCapture.h). ViewportWidget runs it, with the picture of its next scene pass
        inline constexpr auto kViewportCapture = "viewport.capture"_intern;
        /// Switches Game and Editor. Application reads Ctrl+Shift+E from the raw SDL event (RunMode.h), before ImGui, so
        /// this command is fixed: the map lists it, the palette runs it through WidgetManager::RequestToggle().
        inline constexpr auto kModeToggle = "mode.toggle"_intern;
        /// Shows and hides the Profiler panel. Fixed like mode.toggle: ProfilerPanelModel reads Ctrl+Shift+P from the raw SDL event
        /// (Profiler/ProfilerToggle.h) and sends this command, which the asset's `command` turns into the open flag
        inline constexpr auto kViewProfiler = "view.profiler"_intern;
        /// The Profiler panel's buttons (config/panels/ProfilerPanel.xml names them). ProfilerPanelModel owns them and runs them only while its panel is open;
        /// trace takes the literal argument record, restart, stop, write or writeFrames and does nothing for any other text, the rest take none
        inline constexpr auto kProfilerTrace = "profiler.trace"_intern;
        inline constexpr auto kProfilerSpikeLive = "profiler.spikeLive"_intern;
        inline constexpr auto kProfilerSpikeClear = "profiler.spikeClear"_intern;
        inline constexpr auto kProfilerResetZoneAllocs = "profiler.resetZoneAllocs"_intern;
        /// Shows and hides the Console panel (the log). The asset's `command` (config/panels/ConsolePanel.xml) owns the action
        inline constexpr auto kViewConsole = "view.console"_intern;
        /// The Console panel's buttons (config/panels/ConsolePanel.xml names them). ConsolePanelModel owns them and runs them only while its panel is open; all but showClient take no argument
        inline constexpr auto kConsolePause = "console.pause"_intern;
        inline constexpr auto kConsoleClear = "console.clear"_intern;
        inline constexpr auto kConsoleClearOutput = "console.clearOutput"_intern;
        /// Argument: a control client's name. Filters the Console to the `Agent` category and that client's journal lines; ShowConsoleOnClient (Widgets/Console) opens the panel and sends it
        inline constexpr auto kConsoleShowClient = "console.showClient"_intern;
        /// The chat windows (programs in pseudo-terminals, one dock window per chat: config/panels/TerminalChatPanel.xml). The `terminal.*` rows are the window's
        /// buttons and popups: the window's own TerminalChatModel runs them (a window has no "active chat", the bus cannot say which one clicked), and none takes an
        /// argument but `startChat`. `closeConfirm` / `closeCancel` answer the popup that asks first while the program runs. The compose field's: `send` pastes
        /// its text into the program, `insertNode`, `insertAsset` and `insertContext` append the selected node's path, the selected asset's path or the editor
        /// context to it
        inline constexpr auto kTerminalCloseConfirm = "terminal.closeConfirm"_intern;
        inline constexpr auto kTerminalCloseCancel = "terminal.closeCancel"_intern;
        /// The chat's client: `showCalls` opens the Console on its journal lines, `revertTab` takes back the newest steps it authored while nothing else came after
        inline constexpr auto kTerminalShowCalls = "terminal.showCalls"_intern;
        inline constexpr auto kTerminalRevertTab = "terminal.revertTab"_intern;
        inline constexpr auto kTerminalSend = "terminal.send"_intern;
        inline constexpr auto kTerminalInsertNode = "terminal.insertNode"_intern;
        inline constexpr auto kTerminalInsertAsset = "terminal.insertAsset"_intern;
        inline constexpr auto kTerminalInsertContext = "terminal.insertContext"_intern;
        /// The chat's context to the Todo panel: emits TodoNewEntryRequestEvent with the chat's title and program (no argument)
        inline constexpr auto kTerminalFileTodo = "terminal.fileTodo"_intern;
        /// `begin` starts the chat's program with the MCP: it asks the editor's MCP server to start when it does not listen, and also starts an ended program again
        inline constexpr auto kTerminalBegin = "terminal.begin"_intern;
        /// Opens the "New chat" dialog (config/panels/NewChatPanel.xml); `startChat` (argument: a launcher's key, the dialog's table cell) makes the chat, `newChatCancel` closes the dialog
        inline constexpr auto kTerminalNewChat = "terminal.newChat"_intern;
        inline constexpr auto kTerminalStartChat = "terminal.startChat"_intern;
        inline constexpr auto kTerminalNewChatCancel = "terminal.newChatCancel"_intern;
        /// Shows and hides the MCP panel (the server, its token holders and the setup text per agent): the `command` of config/panels/McpConnectPanel.xml
        inline constexpr auto kViewMcpConnect = "view.mcpConnect"_intern;
        /// The MCP panel's buttons (config/panels/McpConnectPanel.xml names them). McpConnectPanelModel owns them and runs them only while its panel is open; none is rebindable.
        /// One prefix, so the list of commands an agent may not run names them with one line. `revoke` and `showCalls` take a client's name as the argument
        inline constexpr auto kMcpConnectStart = "mcpConnect.start"_intern;
        inline constexpr auto kMcpConnectStop = "mcpConnect.stop"_intern;
        inline constexpr auto kMcpConnectCopySetup = "mcpConnect.copySetup"_intern;
        inline constexpr auto kMcpConnectRevoke = "mcpConnect.revoke"_intern;
        inline constexpr auto kMcpConnectShowCalls = "mcpConnect.showCalls"_intern;
        /// Shows and hides the Game panel (the active game's state, actions, fields and methods): the `command` of config/panels/GamePanel.xml
        inline constexpr auto kViewGame = "view.game"_intern;
        /// Shows and hides the Generate panel (art generation): the `command` of config/panels/GeneratePanel.xml
        inline constexpr auto kViewGenerate = "view.generate"_intern;
        /// The Generate panel's buttons (config/panels/GeneratePanel.xml names them). ArtGenPanelModel owns them and runs them only while its panel is open.
        /// Each takes a literal argument that names the action (ArtGenPanelArgs in ArtGenPanelModel.h) and does nothing for any other text, except listen
        /// (play or stop the processed preview) and saveAsOpened (the open command of the Save-as dropdown, which carries none)
        inline constexpr auto kArtGenService = "artgen.service"_intern;
        inline constexpr auto kArtGenSetup = "artgen.setup"_intern;
        inline constexpr auto kArtGenPreset = "artgen.preset"_intern;
        inline constexpr auto kArtGenSaveAsOpened = "artgen.saveAsOpened"_intern;
        inline constexpr auto kArtGenReference = "artgen.reference"_intern;
        inline constexpr auto kArtGenRun = "artgen.run"_intern;
        inline constexpr auto kArtGenAccept = "artgen.accept"_intern;
        inline constexpr auto kArtGenListen = "artgen.listen"_intern;
        /// Show and hide the always-present panels; each panel owns its command. No default chord
        inline constexpr auto kViewSceneEditor = "view.sceneEditor"_intern;
        inline constexpr auto kViewConfigEditor = "view.configEditor"_intern;
        inline constexpr auto kViewFileChanges = "view.fileChanges"_intern;
        inline constexpr auto kViewSpriteLibrary = "view.spriteLibrary"_intern;
        inline constexpr auto kViewViewport = "view.viewport"_intern;
        /// Show and hide the Shaders panel (the `command` of its asset), and the open button of its rows: the argument is the row's `location`, and
        /// ShadersPanelModel runs it only while its panel is open
        inline constexpr auto kViewShaders = "view.shaders"_intern;
        inline constexpr auto kShadersOpen = "shaders.open"_intern;
        /// Shows and hides the Attach panel (editing a running game): the `command` of config/panels/AttachPanel.xml
        inline constexpr auto kViewAttach = "view.attach"_intern;
        /// The Attach panel's buttons (config/panels/AttachPanel.xml names them). AttachPanelModel owns them and runs them only while its panel is open; none takes an argument.
        /// attach is also the address field's `submitCommand`
        inline constexpr auto kRemoteAttach = "remote.attach"_intern;
        inline constexpr auto kRemoteDetach = "remote.detach"_intern;
        /// Show and hide the Asset Browser (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewAssetBrowser = "view.assetBrowser"_intern;
        /// The File changes panel's buttons (config/panels/FileChangesPanel.xml names them). FileChangesPanelModel owns them and runs them only while its panel is open;
        /// fileChanges.apply takes the virtual path of a pending row as the argument and does nothing without one
        inline constexpr auto kFileChangesRescan = "fileChanges.rescan"_intern;
        inline constexpr auto kFileChangesApplyAll = "fileChanges.applyAll"_intern;
        inline constexpr auto kFileChangesApply = "fileChanges.apply"_intern;
        /// Shows and hides the Todo panel (the `command` of config/panels/TodoPanel.xml); hidden at start, no default chord
        inline constexpr auto kViewTodo = "view.todo"_intern;
        /// The Todo panel's buttons. TodoPanelModel owns them and runs them only while its panel is open. sendNow, edit and discard take the id of a pending
        /// entry as the argument and do nothing for one that is not there; the others take none
        inline constexpr auto kTodoSend = "todo.send"_intern;
        inline constexpr auto kTodoSendNow = "todo.sendNow"_intern;
        inline constexpr auto kTodoEdit = "todo.edit"_intern;
        inline constexpr auto kTodoDiscard = "todo.discard"_intern;
        inline constexpr auto kTodoImportLogin = "todo.importLogin"_intern;
        inline constexpr auto kTodoRefresh = "todo.refresh"_intern;
        inline constexpr auto kTodoClearForm = "todo.clearForm"_intern;
        /// Sign in from the tab: signIn starts the device code flow for the store address typed into the field, signInCancel ends a flow that runs. Both are
        /// TodoPanelModel's and take no argument
        inline constexpr auto kTodoSignIn = "todo.signIn"_intern;
        inline constexpr auto kTodoSignInCancel = "todo.signInCancel"_intern;
        /// The Todo panel's Entries tab. TodoEntriesModel owns them and runs them only while its panel is open. select takes the id of an entry of the list and does
        /// nothing for another; the others take none
        inline constexpr auto kTodoEntriesSelect = "todo.entries.select"_intern;
        inline constexpr auto kTodoEntriesClearFilters = "todo.entries.clearFilters"_intern;
        inline constexpr auto kTodoEntriesOpenDashboard = "todo.entries.openDashboard"_intern;
        /// Acts on the selected entry, takes no argument: emits TodoStartAgentRequestEvent, which the chat widget answers with a new chat window
        inline constexpr auto kTodoEntriesStartAgent = "todo.entries.startAgent"_intern;
        /// The Todo panel's Workers tab. TodoWorkersModel runs it only while its panel is open: it reads the workers again at once (never two reads at the same
        /// time) and takes no argument. The tab is read-only; nothing here pauses, stops or queues a worker
        inline constexpr auto kTodoWorkersRefresh = "todo.workers.refresh"_intern;
        /// The Asset Browser's Rescan button: AssetBrowserPanelModel lists the content files again, only while its panel is open
        inline constexpr auto kAssetBrowserRescan = "assetBrowser.rescan"_intern;
        /// Delete and rename of the selected asset: the first two open the dialog that names its users, confirm does it, cancel closes (AssetBrowserPanelModel, only
        /// while its panel is open)
        inline constexpr auto kAssetBrowserDelete = "assetBrowser.delete"_intern;
        inline constexpr auto kAssetBrowserRename = "assetBrowser.rename"_intern;
        inline constexpr auto kAssetBrowserConfirm = "assetBrowser.confirm"_intern;
        inline constexpr auto kAssetBrowserCancel = "assetBrowser.cancel"_intern;
        /// Show and hide the Export window (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewExport = "view.export"_intern;
        /// The Export window's buttons. ExportPanelModel owns them and runs them only while its panel is open; none takes an argument. openFolder and run do
        /// nothing before an export succeeded; run of a web package serves it until stop; check lists the missing and unused assets
        inline constexpr auto kExportStart = "export.start"_intern;
        inline constexpr auto kExportCancel = "export.cancel"_intern;
        inline constexpr auto kExportOpenFolder = "export.openFolder"_intern;
        inline constexpr auto kExportRun = "export.run"_intern;
        inline constexpr auto kExportStop = "export.stop"_intern;
        inline constexpr auto kExportCheck = "export.check"_intern;
        /// Show and hide the Activity panel (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewActivity = "view.activity"_intern;
        /// The Activity panel's Clear button: ActivityPanelModel empties the control journal, only while its panel is open
        inline constexpr auto kActivityClear = "activity.clear"_intern;
        /// The button of a row of the Activity panel: ActivityPanelModel selects the node the argument names (its runtime id), only while its panel is open
        inline constexpr auto kActivitySelectNode = "activity.selectNode"_intern;
        /// Show and hide the History panel (the `command` of its asset; the Edit menu has the item); hidden at start, no default chord
        inline constexpr auto kViewHistory = "view.history"_intern;
        /// The button of a row of the History panel: HistoryPanelModel takes the undo target to the position the argument names, only while its panel is open
        inline constexpr auto kHistoryJump = "history.jump"_intern;
        /// Show and hide the Physics panel (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewPhysics = "view.physics"_intern;
        /// The buttons of the Physics panel: PhysicsPanelModel pauses and resumes the physics, and asks for one step of it, only while its panel is open
        inline constexpr auto kPhysicsPause = "physics.pause"_intern;
        inline constexpr auto kPhysicsStep = "physics.step"_intern;
        /// Show and hide the Particle Editor panel (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewParticleEditor = "view.particleEditor"_intern;
        /// The buttons of the Particle Editor: ParticleEditorModel pauses or resumes the preview of the selected emitter, restarts it and bursts it, only
        /// while its panel is open
        inline constexpr auto kParticlesPause = "particles.pause"_intern;
        inline constexpr auto kParticlesRestart = "particles.restart"_intern;
        inline constexpr auto kParticlesBurst = "particles.burst"_intern;
        /// The Presets section: apply the preset the argument names to the selected emitter as one step of the history, and save its effect under the panel's name
        inline constexpr auto kParticlesApplyPreset = "particles.applyPreset"_intern;
        inline constexpr auto kParticlesSavePreset = "particles.savePreset"_intern;
        /// Show and hide the Field Help panel (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewFieldHelp = "view.fieldHelp"_intern;
        /// The Field Help panel's rows and buttons. FieldHelpPanelModel owns them and runs them only while its panel is open; select takes the name of a
        /// field of the chosen class as the argument
        inline constexpr auto kFieldHelpSelect = "fieldHelp.select"_intern;
        inline constexpr auto kFieldHelpSave = "fieldHelp.save"_intern;
        inline constexpr auto kFieldHelpRevert = "fieldHelp.revert"_intern;
        /// Show and hide the String Table panel (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewStringTable = "view.stringTable"_intern;
        /// The String Table panel's buttons. StringTablePanelModel owns them and runs them only while its panel is open; select takes a key as the
        /// argument, addKey and renameKey take the name from the panel's field
        inline constexpr auto kStringTableSelect = "stringTable.select"_intern;
        inline constexpr auto kStringTableSave = "stringTable.save"_intern;
        inline constexpr auto kStringTableRevert = "stringTable.revert"_intern;
        inline constexpr auto kStringTableAddKey = "stringTable.addKey"_intern;
        inline constexpr auto kStringTableRenameKey = "stringTable.renameKey"_intern;
        inline constexpr auto kStringTableDeleteKey = "stringTable.deleteKey"_intern;
        inline constexpr auto kStringTableDeleteConfirm = "stringTable.deleteConfirm"_intern;
        inline constexpr auto kStringTableDeleteCancel = "stringTable.deleteCancel"_intern;
        /// Show and hide the Theme Editor panel (the `command` of its asset); hidden at start, no default chord
        inline constexpr auto kViewThemeEditor = "view.themeEditor"_intern;
        /// The Theme Editor panel's buttons. ThemeEditorPanelModel owns them and runs them only while its panel is open; duplicate takes the name from the panel's field,
        /// setColor takes a token and a colour in any text form of `UIText::ParseColor` ("panel #223344") as the argument
        inline constexpr auto kThemeEditorSave = "themeEditor.save"_intern;
        inline constexpr auto kThemeEditorRevert = "themeEditor.revert"_intern;
        inline constexpr auto kThemeEditorDuplicate = "themeEditor.duplicate"_intern;
        inline constexpr auto kThemeEditorSetColor = "themeEditor.setColor"_intern;
        /// The Game panel's buttons (config/panels/GamePanel.xml names them). GamePanelAssetModel owns them and runs them only while its panel is open;
        /// perform and call take the index of a row of the actions or the methods as the argument, copyState and reset take none
        inline constexpr auto kGamePanelReset = "gamePanel.reset"_intern;
        inline constexpr auto kGamePanelPerform = "gamePanel.perform"_intern;
        inline constexpr auto kGamePanelCall = "gamePanel.call"_intern;
        inline constexpr auto kGamePanelCopyState = "gamePanel.copyState"_intern;
        /// The Config Editor's buttons and popups (config/panels/ConfigEditorPanel.xml names them). ConfigEditorPanelModel owns them and runs them only while its
        /// panel is open; select takes the name of a loaded config as the argument and does nothing for any other text, the rest take none
        inline constexpr auto kConfigEditorSelect = "configEditor.select"_intern;
        inline constexpr auto kConfigEditorReload = "configEditor.reload"_intern;
        inline constexpr auto kConfigEditorReloadDiscard = "configEditor.reloadDiscard"_intern;
        inline constexpr auto kConfigEditorReloadCancel = "configEditor.reloadCancel"_intern;
        inline constexpr auto kConfigEditorSwitchDiscard = "configEditor.switchDiscard"_intern;
        inline constexpr auto kConfigEditorSwitchCancel = "configEditor.switchCancel"_intern;
        /// The Sprite Library's buttons and fields (config/panels/SpriteLibraryPanel.xml names them). SpriteLibraryPanelModel owns them and runs them only while its
        /// panel is open; none takes an argument. rename is the name field's `commitCommand`, dropAccept and dropCancel the buttons of the "Add sprite" dialog,
        /// sliceFindIslands and sliceAdd the buttons of the Slice sheet section, atlasName the group field's `commitCommand`, pack and unpack the buttons of the
        /// Atlas section; `texture.save` is not one of them (the model takes it while closed too)
        inline constexpr auto kSpriteLibraryRename = "spriteLibrary.rename"_intern;
        inline constexpr auto kSpriteLibraryRescan = "spriteLibrary.rescan"_intern;
        inline constexpr auto kSpriteLibraryAdd = "spriteLibrary.add"_intern;
        inline constexpr auto kSpriteLibraryDelete = "spriteLibrary.delete"_intern;
        inline constexpr auto kSpriteLibraryDropAccept = "spriteLibrary.dropAccept"_intern;
        inline constexpr auto kSpriteLibraryDropCancel = "spriteLibrary.dropCancel"_intern;
        inline constexpr auto kSpriteLibrarySliceFindIslands = "spriteLibrary.sliceFindIslands"_intern;
        inline constexpr auto kSpriteLibrarySliceAdd = "spriteLibrary.sliceAdd"_intern;
        inline constexpr auto kSpriteLibraryAtlasName = "spriteLibrary.atlasName"_intern;
        inline constexpr auto kSpriteLibraryPack = "spriteLibrary.pack"_intern;
        inline constexpr auto kSpriteLibraryUnpack = "spriteLibrary.unpack"_intern;
        /// The Preferences window's "save now": the `commitCommand` of its controls (config/panels/PreferencesPanel.xml). PreferencesPanelModel owns it and runs it
        /// only while its panel is open; it takes no argument
        inline constexpr auto kPreferencesCommit = "preferences.commit"_intern;
        /// The Preferences window's Hotkeys tab (config/panels/PreferencesPanel.xml names them). PreferencesPanelModel owns them and runs them only while its panel
        /// is open; rebind, clear and reset take the id of a command of the table as the argument and ignore an unknown or fixed one, the rest take none.
        /// cancelRebind is also the `closeCommand` of the Rebind Shortcut popup
        inline constexpr auto kPreferencesRebind = "preferences.rebind"_intern;
        inline constexpr auto kPreferencesClear = "preferences.clear"_intern;
        inline constexpr auto kPreferencesReset = "preferences.reset"_intern;
        inline constexpr auto kPreferencesResetAll = "preferences.resetAll"_intern;
        inline constexpr auto kPreferencesSwap = "preferences.swap"_intern;
        inline constexpr auto kPreferencesCancelRebind = "preferences.cancelRebind"_intern;
        /// The Save Layout dialog (config/panels/EditorDialogsPanel.xml names them). EditorDialogsModel owns them and `view.saveLayout` opens it; none takes an argument.
        /// save is both the Save and the Overwrite button, enter the name field's `submitCommand` (saves a new name only), cancel also the popup's `closeCommand`
        inline constexpr auto kLayoutsSaveDialogSave = "layouts.saveDialog.save"_intern;
        inline constexpr auto kLayoutsSaveDialogEnter = "layouts.saveDialog.enter"_intern;
        inline constexpr auto kLayoutsSaveDialogCancel = "layouts.saveDialog.cancel"_intern;
        /// The Scene Editor's Add Node and Add Component dialogs (config/panels/SceneDialogsPanel.xml names them). SceneDialogsModel owns them. addNode is the OK button
        /// and the name field's `submitCommand`, addComponent takes the class name of a row as the argument and does nothing for an unknown one, cancel is both buttons
        /// and both popups' `closeCommand`
        inline constexpr auto kSceneDialogsAddNode = "sceneDialogs.addNode"_intern;
        inline constexpr auto kSceneDialogsAddComponent = "sceneDialogs.addComponent"_intern;
        inline constexpr auto kSceneDialogsCancel = "sceneDialogs.cancel"_intern;
        /// The Layouts and Delete Layout menus of the menu bar (config/panels/MainMenuPanel.xml names them). MainMenuModel owns them. menuOpened is the menus' `openCommand`
        /// (the folder is read again); load and delete take the name of a saved layout as the argument and do nothing for an empty or unknown one
        inline constexpr auto kLayoutsMenuOpened = "layouts.menuOpened"_intern;
        inline constexpr auto kLayoutsLoad = "layouts.load"_intern;
        inline constexpr auto kLayoutsDelete = "layouts.delete"_intern;
        /// Shows and hides the Pool Strings panel: the `command` of config/panels/PoolStringsPanel.xml
        inline constexpr auto kViewPoolStrings = "view.poolStrings"_intern;
        /// A button of the Pool Strings panel. PoolStringsPanelModel owns it and runs it only while its panel is open; it takes no argument
        inline constexpr auto kPoolStringsRefresh = "poolStrings.refresh"_intern;
        /// The Clear button of the Pool Strings panel's records, owned like `poolStrings.refresh`; it takes no argument
        inline constexpr auto kPoolStringsClearRecords = "poolStrings.clearRecords"_intern;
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

        EditorPreferencesChangedEvent() = default;
        EditorPreferencesChangedEvent(bool grid, int32_t step, const PreviewSettings& previewSettings, ViewportInputMode inputMode, String editor, Vector<String> history)
            : viewportGrid(grid), viewportGridStep(step), preview(previewSettings), viewportInputMode(inputMode), externalEditor(std::move(editor)), consoleHistory(std::move(history)) {}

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

}  // namespace BECore
