#include "EditorCommands.h"

#include <Generated/EditorCommands.gen.hpp>

namespace BECore {

    namespace {

        constexpr KeyChord kCtrlK{ImGuiKey_K, kChordModCtrl};
        constexpr KeyChord kCtrlP{ImGuiKey_P, kChordModCtrl};
        constexpr KeyChord kCtrlComma{ImGuiKey_Comma, kChordModCtrl};
        constexpr KeyChord kCtrlS{ImGuiKey_S, kChordModCtrl};
        constexpr KeyChord kCtrlShiftS{ImGuiKey_S, kChordModCtrl | kChordModShift};
        constexpr KeyChord kCtrlShiftE{ImGuiKey_E, kChordModCtrl | kChordModShift};
        constexpr KeyChord kCtrlShiftP{ImGuiKey_P, kChordModCtrl | kChordModShift};
        constexpr KeyChord kCtrlShiftL{ImGuiKey_L, kChordModCtrl | kChordModShift};
        constexpr KeyChord kCtrlShiftG{ImGuiKey_G, kChordModCtrl | kChordModShift};
        constexpr KeyChord kF6{ImGuiKey_F6, 0};
        constexpr KeyChord kF7{ImGuiKey_F7, 0};
        constexpr KeyChord kF8{ImGuiKey_F8, 0};
        constexpr KeyChord kF9{ImGuiKey_F9, 0};
        constexpr KeyChord kAltLeft{ImGuiKey_LeftArrow, kChordModAlt};
        constexpr KeyChord kAltRight{ImGuiKey_RightArrow, kChordModAlt};
        constexpr KeyChord kCtrlZ{ImGuiKey_Z, kChordModCtrl};
        constexpr KeyChord kCtrlShiftZ{ImGuiKey_Z, kChordModCtrl | kChordModShift};

        /// One row of the table. The category is not here: it comes from the id's `BE_EDITOR_COMMAND` marker
        struct Row {
            PoolString id;
            StringView title;
            Optional<KeyChord> defaultChord;
            bool rebindable = true;
            bool repeats = false;
            bool idleOnly = false;
            bool inMenu = false;
            Optional<KeyChord> extraChord = std::nullopt;
            SceneGroupRule sceneGroup = SceneGroupRule::Nothing;
        };

        /// Marks a row the menu of its category lists by itself
        Row InMenu(Row row) {
            row.inMenu = true;
            return row;
        }

        Row WithExtraChord(Row row, KeyChord chord) {
            row.extraChord = chord;
            return row;
        }

        /// Marks a row that writes the scene or changes which scene is open (`EditorCommand::sceneGroup`)
        Row WritesScene(Row row) {
            row.sceneGroup = SceneGroupRule::Others;
            return row;
        }

        /// Marks a row that saves, takes back, or may drop the group by taking a content file in or removing one
        Row SavesOrTakesBack(Row row) {
            row.sceneGroup = SceneGroupRule::Never;
            return row;
        }

        /// The category of the marker of @p id. An id with no marker is a declaration error that BagiEditorCommands and EditorCommandCategoryTest report
        EditorCommandCategory GeneratedCategory(PoolString id) {
            for (const GeneratedEditorCommand& generated : GetGeneratedEditorCommands()) {
                if (generated.id == id.ToStringView()) {
                    return generated.category;
                }
            }
            LOG_ERROR("Editor command '{}' has no BE_EDITOR_COMMAND marker", id.ToStringView());
            ASSERT(false);
            return EditorCommandCategory::View;
        }

        Vector<EditorCommand> BuildTable(Span<const Row> rows) {
            Vector<EditorCommand> table;
            table.reserve(rows.size());
            for (const Row& row : rows) {
                table.push_back({row.id, GeneratedCategory(row.id), row.title, row.defaultChord, row.rebindable, row.repeats, row.idleOnly, row.inMenu, row.extraChord, row.sceneGroup});
            }
            return table;
        }

        const Vector<EditorCommand>& CommandTable() {
            using namespace EditorCommandIds;
            static const Row rows[] = {
                {kProjectNew, "New App", std::nullopt, true},
                {kProjectNewCreate, "New App: Create", std::nullopt, false},
                {kProjectNewChooseFolder, "New App: Choose Folder", std::nullopt, false},
                {kProjectNewCancel, "New App: Cancel", std::nullopt, false},
                {kProjectOpen, "Open Project", std::nullopt, true},
                {kProjectOpenClose, "Open Project: Close", std::nullopt, false},
                {kProjectLists, "Project Lists", std::nullopt, true},
                {kProjectListsClose, "Project Lists: Close", std::nullopt, false},
                {kProjectListsFolder, "Project Lists: Open Folder", std::nullopt, false},
                {kProjectListsOpenLocal, "Project Lists: Open", std::nullopt, false},
                {kProjectListsOpenBuild, "Project Lists: Open Sent", std::nullopt, false},
                {kProjectListsRefresh, "Project Lists: Refresh", std::nullopt, false},
                {kProjectListsCancel, "Project Lists: Cancel Download", std::nullopt, false},
                {kProjectFetch, "Fetch Sent Project", std::nullopt, false},
                {kProjectSend, "Send Project to Artifacts", std::nullopt, true},
                {kProjectSendStart, "Send Project: Send", std::nullopt, false},
                {kProjectSendCancel, "Send Project: Cancel Send", std::nullopt, false},
                {kProjectSendClose, "Send Project: Close", std::nullopt, false},
                {kHelpOpenRelease, "Open Release Page", std::nullopt, false},
                {kHelpUpdateApp, "Update the App", std::nullopt, false},
                {kHelpCancelUpdate, "Cancel the Update", std::nullopt, false},
                {kHelpGetEditor, "Get the Editor to Make an App", std::nullopt, false},
                {kEditLayerExport, "Export Changes", std::nullopt, false},
                {kEditLayerDiscard, "Discard My Edits", std::nullopt, false},
                WithExtraChord({kViewCommandPalette, "Find", kCtrlP, true}, kCtrlK),
                {kViewPreferences, "Preferences", kCtrlComma, true},
                {kViewResetLayout, "Reset Layout", std::nullopt, true},
                InMenu({kViewAllPanels, "All Panels", std::nullopt, true}),
                {kViewSaveLayout, "Save Layout As", std::nullopt, true},
                {kViewLayoutAuto, "Layout: Auto", std::nullopt, false},
                {kViewLayoutDesktop, "Layout: Desktop", std::nullopt, false},
                {kViewLayoutPhone, "Layout: Phone", std::nullopt, false},
                {kPhoneOpen, "Phone: Open Page", std::nullopt, false},
                {kViewMovePanelLeft, "Panel: Move To The Left", std::nullopt, false},
                {kViewMovePanelBottom, "Panel: Move Under The Viewport", std::nullopt, false},
                {kViewMovePanelWindow, "Panel: Move Into A Window", std::nullopt, false},
                {kViewMovePanelRight, "Panel: Move To The Right", std::nullopt, false},
                {kViewPinPanel, "Panel: Pin Its Tab", std::nullopt, false},
                {kViewUnpinPanel, "Panel: Unpin Its Tab", std::nullopt, false},
                {kWorkspaceScene, "Workspace: Scene", std::nullopt, true},
                {kWorkspaceUI, "Workspace: UI", std::nullopt, true},
                {kWorkspaceAnimation, "Workspace: Animation", std::nullopt, true},
                {kWorkspaceProfiling, "Workspace: Profiling", std::nullopt, true},
                {kWorkspaceAgents, "Workspace: Agents", std::nullopt, true},
                {kWorkspaceChat, "Workspace: Chat", std::nullopt, true},
                SavesOrTakesBack({kEditUndo, "Undo", kCtrlZ, false, true, true}),
                SavesOrTakesBack({kEditRedo, "Redo", kCtrlShiftZ, false, true, true}),
                SavesOrTakesBack(InMenu({kSceneSave, "Save Scene", kCtrlS, true})),
                SavesOrTakesBack({kFileSaveAll, "Save All", std::nullopt, true}),
                {kDocumentBrowse, "Open Document", std::nullopt, true},
                {kDocumentBrowseClose, "Documents: Close Dialog", std::nullopt, false},
                {kDocumentNew, "Document: New", std::nullopt, false},
                {kDocumentOpen, "Document: Open", std::nullopt, false},
                {kDocumentSave, "Save Document", std::nullopt, true},
                {kDocumentReload, "Document: Reload From Disk", std::nullopt, false},
                {kDocumentSaveOverDisk, "Document: Save Over Disk", std::nullopt, false},
                {kDocumentSaveRefusedCancel, "Document: Cancel Refused Save", std::nullopt, false},
                {kDocumentClose, "Close Document", std::nullopt, true},
                {kDocumentUnsavedSave, "Unsaved Document: Save", std::nullopt, false},
                {kDocumentUnsavedDiscard, "Unsaved Document: Discard", std::nullopt, false},
                {kDocumentUnsavedCancel, "Unsaved Document: Cancel", std::nullopt, false},
                {kDocumentShowPanels, "Document: Show Panels", std::nullopt, false},
                {kSceneEditorAddComponent, "Add Component", std::nullopt, false},
                SavesOrTakesBack({kSceneEditorNewNodeFile, "New Node File", std::nullopt, false}),
                WritesScene({kSceneEditorAddNodeFile, "Add Node File", std::nullopt, false}),
                {kSceneEditorSelectNode, "Select Node", std::nullopt, false},
                WritesScene({kSceneEditorRenameNode, "Apply Node Name", std::nullopt, false}),
                SavesOrTakesBack({kSceneEditorReloadFromDisk, "Scene: Reload From Disk", std::nullopt, false}),
                SavesOrTakesBack({kSceneEditorSaveOverDisk, "Scene: Save Over Disk", std::nullopt, false}),
                {kSceneEditorSelectionBack, "Selection Back", kAltLeft, true},
                {kSceneEditorSelectionForward, "Selection Forward", kAltRight, true},
                SavesOrTakesBack({kConfigSave, "Save Config", kCtrlShiftS, true}),
                {kTextureSave, "Save Texture", std::nullopt, true},
                {kPlayPlay, "Play / Stop", std::nullopt, true},
                {kPlayPause, "Pause / Resume", kF6, true},
                {kPlayStep, "Step One Frame", kF7, true, true},
                {kPlayTimeScale, "Play Speed", std::nullopt, false},
                {kPlayClearSaves, "Clear Saved Data", std::nullopt, false},
                InMenu({kPlaySaveState, "Save State", std::nullopt, true}),
                InMenu({kPlayLoadState, "Load State", std::nullopt, true}),
                {kViewportInputMode, "Toggle Viewport Clicks: App / Editor", kF8, true},
                {kViewportToolTranslate, "Viewport Tool: Move", std::nullopt, true},
                {kViewportToolRotate, "Viewport Tool: Rotate", std::nullopt, true},
                {kViewportToolScale, "Viewport Tool: Scale", std::nullopt, true},
                {kViewportToolCollider, "Viewport Tool: Collider", std::nullopt, true},
                {kViewportGizmoSpace, "Viewport Gizmo: World / Local", std::nullopt, true},
                {kViewportSnap, "Viewport Snap: On / Off", std::nullopt, true},
                {kViewportFrameSelected, "Viewport: Frame Selection", std::nullopt, true},
                {kViewportCameraReset, "Viewport: Reset Camera", std::nullopt, true},
                {kViewportCapture, "Viewport: Save Image As PNG", kF9, true},
                {kViewportPreviewOff, "Viewport: End Level Preview", std::nullopt, true},
                {kModeToggle, "Switch Play and Editor", kCtrlShiftE, false},
                InMenu({kViewProfiler, "Profiler", kCtrlShiftP, false}),
                {kProfilerTrace, "Profiler: Chrome Trace (record, restart, stop, write)", std::nullopt, true},
                {kProfilerSpikeLive, "Profiler: Back To The Live Frame", std::nullopt, true},
                {kProfilerSpikeClear, "Profiler: Clear Spikes", std::nullopt, true},
                {kProfilerResetZoneAllocs, "Profiler: Reset Allocations Per Zone", std::nullopt, true},
                InMenu({kViewConsole, "Console", kCtrlShiftL, true}),
                {kTerminalCloseConfirm, "Chat: Close The Running Chat", std::nullopt, false},
                {kTerminalCloseCancel, "Chat: Keep The Running Chat", std::nullopt, false},
                {kTerminalShowCalls, "Chat: Show The Chat's Calls In The Console", std::nullopt, false},
                {kTerminalRevertTab, "Chat: Revert What The Chat's Agent Changed", std::nullopt, false},
                {kTerminalInsertNode, "Chat: Paste The Selected Node's Path", std::nullopt, false},
                {kTerminalInsertAsset, "Chat: Paste The Selected Asset's Path", std::nullopt, false},
                {kTerminalInsertContext, "Chat: Paste The Editor Context", std::nullopt, false},
                {kTerminalDetach, "Chat: Send Nothing With The Next Message", std::nullopt, false},
                {kTerminalFileTodo, "Chat: File The Chat As A Todo Entry", std::nullopt, false},
                {kTerminalBegin, "Chat: Begin With The MCP", std::nullopt, false},
                InMenu({kViewAgent, "Agent Column", std::nullopt, true}),
                InMenu({kTerminalNewChat, "New Chat...", std::nullopt, false}),
                {kTerminalStartChat, "Chat: Start The Chosen Program", std::nullopt, false},
                {kTerminalNewChatCancel, "Chat: Cancel The New Chat Dialog", std::nullopt, false},
                InMenu({kViewMcpConnect, "MCP", std::nullopt, true}),
                {kMcpConnectStart, "MCP: Start The Server", std::nullopt, false},
                {kMcpConnectStop, "MCP: Stop The Server", std::nullopt, false},
                {kMcpConnectCopySetup, "MCP: Copy The Setup For An Agent", std::nullopt, false},
                {kMcpConnectRevoke, "MCP: Revoke A Client", std::nullopt, false},
                {kMcpConnectShowCalls, "MCP: Show A Client's Calls In The Console", std::nullopt, false},
                InMenu({kViewApp, "App Panel", kCtrlShiftG, true}),
                InMenu({kViewSceneEditor, "Scene Editor", std::nullopt, true}),
                {kViewConfigEditor, "Files: Show Configs", std::nullopt, true},
                InMenu({kViewFileChanges, "File Changes", std::nullopt, true}),
                {kViewSpriteLibrary, "Files: Show Sprites", std::nullopt, true},
                InMenu({kViewViewport, "Viewport", std::nullopt, true}),
                InMenu({kViewShaders, "Shaders", std::nullopt, true}),
                {kShadersOpen, "Shaders: Open File", std::nullopt, false},
                InMenu({kViewAssetBrowser, "Files", std::nullopt, true}),
                InMenu({kViewGenerate, "Generate Art", std::nullopt, true}),
                InMenu({kViewArtInbox, "Art Inbox", std::nullopt, true}),
                InMenu({kViewArtSources, "Art Sources", std::nullopt, true}),
                InMenu({kViewAttach, "Attach to a Running App", std::nullopt, true}),
                {kRemoteAttach, "Attach: Connect", std::nullopt, false},
                {kRemoteDetach, "Attach: Detach", std::nullopt, false},
                {kArtGenService, "Generate: Service (start, disconnect)", std::nullopt, false},
                {kArtGenSetup, "Generate: Setup (plan, install, start, stop, cancel, dismiss)", std::nullopt, false},
                {kArtGenPreset, "Generate: Preset (new, duplicate, save, saveAs, revert, resetSize, acceptDefaults, takeSlot, removeReference)", std::nullopt, false},
                {kArtGenSaveAsOpened, "Generate: Save Preset As Opened", std::nullopt, false},
                {kArtGenReference, "Generate: Reference (useFile, clear, useSprite, useShape)", std::nullopt, false},
                {kArtGenRun, "Generate: Run (generate, cancel)", std::nullopt, false},
                WritesScene({kArtGenAccept, "Generate: Accept (image, sound)", std::nullopt, false}),
                {kArtGenListen, "Generate: Listen As Accepted", std::nullopt, false},
                {kArtGenPasteToken, "Generate: Paste GPU Machine Token", std::nullopt, false},
                {kArtGenSignOut, "Generate: Sign Out of My GPU Machine", std::nullopt, false},
                {kArtInboxRefresh, "Art Inbox: Refresh", std::nullopt, false},
                {kArtInboxSelect, "Art Inbox: Pick Order", std::nullopt, false},
                {kArtInboxGet, "Art Inbox: Get Files", std::nullopt, false},
                {kArtInboxChoose, "Art Inbox: Choose Variant", std::nullopt, false},
                {kArtInboxReject, "Art Inbox: Reject Variant", std::nullopt, false},
                {kArtInboxUnmark, "Art Inbox: Unmark Variant", std::nullopt, false},
                {kArtInboxRejectOrder, "Art Inbox: Reject Order", std::nullopt, false},
                {kArtInboxListen, "Art Inbox: Play or Stop Sound", std::nullopt, false},
                WritesScene({kArtInboxAccept, "Art Inbox: Accept Variant", std::nullopt, false}),
                {kArtSourcesRefresh, "Art Sources: Refresh", std::nullopt, false},
                {kArtSourcesUse, "Art Sources: Use As The Default", std::nullopt, false},
                {kFileChangesRescan, "File Changes: Rescan", std::nullopt, true},
                SavesOrTakesBack({kFileChangesApplyAll, "File Changes: Apply All", std::nullopt, true}),
                SavesOrTakesBack({kFileChangesApply, "File Changes: Apply One", std::nullopt, true}),
                InMenu({kViewTodo, "Todo", std::nullopt, true}),
                {kTodoSend, "Todo: Send Entry", std::nullopt, false},
                {kTodoSendNow, "Todo: Send Waiting Entry Now", std::nullopt, false},
                {kTodoEdit, "Todo: Edit Refused Entry", std::nullopt, false},
                {kTodoDiscard, "Todo: Discard Waiting Entry", std::nullopt, false},
                {kTodoRefresh, "Todo: Refresh", std::nullopt, false},
                {kTodoClearForm, "Todo: Clear Form", std::nullopt, false},
                {kTodoSignIn, "Todo: Sign In", std::nullopt, false},
                {kTodoSignInCancel, "Todo: Cancel Sign-In", std::nullopt, false},
                {kTodoEntriesSelect, "Todo: Select Entry", std::nullopt, false},
                {kTodoEntriesClearFilters, "Todo: Clear Entry Filters", std::nullopt, false},
                {kTodoEntriesOpenDashboard, "Todo: Open Dashboard", std::nullopt, false},
                {kTodoEntriesStartAgent, "Todo: Start An Agent On The Selected Entry", std::nullopt, false},
                {kTodoWorkersRefresh, "Todo: Refresh Workers", std::nullopt, false},
                {kAssetBrowserRescan, "Files: Rescan", std::nullopt, false},
                {kAssetBrowserDelete, "Files: Delete Asset", std::nullopt, false},
                {kAssetBrowserRename, "Files: Rename Asset", std::nullopt, false},
                {kAssetBrowserMake, "Files: New File", std::nullopt, false},
                SavesOrTakesBack({kAssetBrowserConfirm, "Files: Confirm Dialog", std::nullopt, false}),
                {kAssetBrowserCancel, "Files: Cancel Dialog", std::nullopt, false},
                {kAssetBrowserReveal, "Files: Reveal A File Or Folder", std::nullopt, false},
                {kAssetBrowserFilter, "Files: Show One Kind Of File", std::nullopt, false},
                {kAssetBrowserCollapseAll, "Files: Collapse All Folders", std::nullopt, false},
                {kAssetBrowserToggleGrid, "Files: Switch Tree And Grid", std::nullopt, false},
                {kAssetBrowserCloseFile, "Files: Close The Chosen File", std::nullopt, false},
                InMenu({kViewExport, "Export", std::nullopt, true}),
                {kExportStart, "Export: Start", std::nullopt, false},
                {kExportCancel, "Export: Cancel", std::nullopt, false},
                {kExportOpenFolder, "Export: Open Folder", std::nullopt, false},
                {kExportRun, "Export: Run", std::nullopt, false},
                {kExportStop, "Export: Stop Server", std::nullopt, false},
                {kExportCheck, "Export: Check Assets", std::nullopt, false},
                {kExportOpenPage, "Export: Open Artifacts Page", std::nullopt, false},
                {kExportUpload, "Export: Upload to Artifacts", std::nullopt, false},
                {kExportUploadAnyway, "Export: Upload Anyway", std::nullopt, false},
                {kExportListDevices, "Export: List Devices", std::nullopt, false},
                {kExportRunOnDevice, "Export: Run on Device", std::nullopt, false},
                {kExportOpenScreenshot, "Export: Open Device Screenshot", std::nullopt, false},
                InMenu({kViewActivity, "Activity", std::nullopt, true}),
                {kActivityClear, "Activity: Clear", std::nullopt, false},
                {kActivitySelectNode, "Activity: Select Node", std::nullopt, false},
                {kViewHistory, "History", std::nullopt, true},
                SavesOrTakesBack({kHistoryJump, "History: Jump To Step", std::nullopt, false}),
                {kHistoryRestore, "History: Restore Project Files", std::nullopt, false},
                SavesOrTakesBack({kHistoryRestoreFile, "History: Restore One File", std::nullopt, false}),
                SavesOrTakesBack({kHistoryRestoreConfirm, "History: Restore All Listed Files", std::nullopt, false}),
                {kHistoryRestoreCancel, "History: Cancel Restore", std::nullopt, false},
                InMenu({kViewPhysics, "Physics", std::nullopt, true}),
                {kPhysicsPause, "Physics: Pause Or Resume", std::nullopt, false},
                {kPhysicsStep, "Physics: Step", std::nullopt, false},
                InMenu({kViewScenarios, "Scenarios", std::nullopt, true}),
                {kScenarioRun, "Scenarios: Run One", std::nullopt, false},
                {kScenarioRunAll, "Scenarios: Run All", std::nullopt, false},
                {kScenarioStop, "Scenarios: Stop", std::nullopt, false},
                {kScenarioRecord, "Scenarios: Record", std::nullopt, false},
                {kScenarioStopRecording, "Scenarios: Stop Recording", std::nullopt, false},
                InMenu({kViewParticleEditor, "Particle Editor", std::nullopt, true}),
                {kParticlesPause, "Particles: Pause Or Resume Preview", std::nullopt, false},
                {kParticlesRestart, "Particles: Restart Preview", std::nullopt, false},
                {kParticlesBurst, "Particles: Burst", std::nullopt, false},
                WritesScene({kParticlesApplyPreset, "Particles: Apply Preset", std::nullopt, false}),
                {kParticlesSavePreset, "Particles: Save As Preset", std::nullopt, false},
                InMenu({kViewFieldHelp, "Field Help", std::nullopt, true}),
                {kFieldHelpSelect, "Field Help: Select Field", std::nullopt, false},
                {kFieldHelpSave, "Field Help: Save", std::nullopt, false},
                {kFieldHelpRevert, "Field Help: Revert", std::nullopt, false},
                InMenu({kViewStringTable, "String Table", std::nullopt, true}),
                {kStringTableSelect, "String Table: Select Key", std::nullopt, false},
                SavesOrTakesBack({kStringTableSave, "String Table: Save", std::nullopt, false}),
                {kStringTableRevert, "String Table: Revert", std::nullopt, false},
                {kStringTableAddKey, "String Table: Add Key", std::nullopt, false},
                {kStringTableRenameKey, "String Table: Rename Key", std::nullopt, false},
                {kStringTableDeleteKey, "String Table: Delete Key", std::nullopt, false},
                {kStringTableDeleteConfirm, "String Table: Confirm Delete", std::nullopt, false},
                {kStringTableDeleteCancel, "String Table: Cancel Delete", std::nullopt, false},
                {kStringTableMakePlural, "String Table: Make Plural", std::nullopt, false},
                InMenu({kViewSheet, "Sheet", std::nullopt, true}),
                {kSheetSelect, "Sheet: Select Sheet", std::nullopt, false},
                {kSheetEdit, "Sheet: Edit Config", std::nullopt, false},
                {kSheetCopyLatex, "Sheet: Copy LaTeX", std::nullopt, false},
                {kSheetExportLatex, "Sheet: Export LaTeX", std::nullopt, false},
                {kSheetFill, "Sheet: Fill Report", std::nullopt, false},
                InMenu({kViewThemeEditor, "Theme Editor", std::nullopt, true}),
                {kThemeEditorSave, "Theme Editor: Save", std::nullopt, false},
                {kThemeEditorRevert, "Theme Editor: Revert", std::nullopt, false},
                {kThemeEditorDuplicate, "Theme Editor: Duplicate Theme", std::nullopt, false},
                {kThemeEditorSetColor, "Theme Editor: Set Colour", std::nullopt, false},
                {kConsolePause, "Console: Pause / Resume", std::nullopt, true},
                {kConsoleClear, "Console: Clear Log", std::nullopt, true},
                {kConsoleClearOutput, "Console: Clear Output", std::nullopt, true},
                {kConsoleShowClient, "Console: Show Client Calls", std::nullopt, false},
                {kAppPanelReset, "App Panel: Reset", std::nullopt, true},
                {kAppPanelPerform, "App Panel: Perform", std::nullopt, true},
                {kAppPanelCall, "App Panel: Call", std::nullopt, true},
                {kAppPanelCopyState, "App Panel: Copy State", std::nullopt, true},
                {kConfigEditorSelect, "Files: Select Config", std::nullopt, false},
                SavesOrTakesBack({kConfigEditorReload, "Config: Reload", std::nullopt, false}),
                SavesOrTakesBack({kConfigEditorReloadDiscard, "Config: Discard And Reload", std::nullopt, false}),
                {kConfigEditorReloadCancel, "Config: Cancel Reload", std::nullopt, false},
                SavesOrTakesBack({kConfigEditorSaveOverDisk, "Config: Save Over Disk", std::nullopt, false}),
                {kConfigEditorSaveRefusedCancel, "Config: Cancel Save Over", std::nullopt, false},
                {kSpriteLibraryRename, "Sprite Library: Rename", std::nullopt, false},
                {kSpriteLibrarySelect, "Sprite Library: Select Sprite", std::nullopt, false},
                {kSpriteLibraryRescan, "Sprite Library: Rescan Textures", std::nullopt, false},
                {kSpriteLibraryAdd, "Sprite Library: Add Sprite", std::nullopt, false},
                {kSpriteLibraryDelete, "Sprite Library: Delete Sprite", std::nullopt, false},
                {kSpriteLibraryDropAccept, "Sprite Library: Accept Dropped Variant", std::nullopt, false},
                {kSpriteLibraryDropCancel, "Sprite Library: Cancel Dropped Variant", std::nullopt, false},
                {kSpriteLibrarySliceFindIslands, "Sprite Library: Find Islands", std::nullopt, false},
                {kSpriteLibrarySliceAdd, "Sprite Library: Add Sliced Sprites", std::nullopt, false},
                {kSpriteLibraryAtlasName, "Sprite Library: Set Atlas Group", std::nullopt, false},
                {kSpriteLibraryPack, "Sprite Library: Pack Atlas", std::nullopt, false},
                {kSpriteLibraryUnpack, "Sprite Library: Unpack Atlas", std::nullopt, false},
                {kSpriteLibraryReloadLibrary, "Sprite Library: Reload From Disk", std::nullopt, false},
                {kSpriteLibrarySaveOverDisk, "Sprite Library: Save Over Disk", std::nullopt, false},
                {kPreferencesCommit, "Preferences: Save", std::nullopt, false},
                {kPreferencesRebind, "Preferences: Rebind Shortcut", std::nullopt, false},
                {kPreferencesClear, "Preferences: Clear Shortcut", std::nullopt, false},
                {kPreferencesReset, "Preferences: Reset Shortcut", std::nullopt, false},
                {kPreferencesResetAll, "Preferences: Reset All Shortcuts", std::nullopt, false},
                {kPreferencesSwap, "Preferences: Swap Shortcut", std::nullopt, false},
                {kPreferencesCancelRebind, "Preferences: Cancel Rebind", std::nullopt, false},
                {kLayoutsMenuOpened, "Rescan Saved Layouts", std::nullopt, false},
                {kLayoutsLoad, "Load Saved Layout", std::nullopt, false},
                {kLayoutsDelete, "Delete Saved Layout", std::nullopt, false},
                {kLayoutsSaveDialogSave, "Save Layout Dialog: Save", std::nullopt, false},
                {kLayoutsSaveDialogEnter, "Save Layout Dialog: Enter", std::nullopt, false},
                {kLayoutsSaveDialogCancel, "Save Layout Dialog: Cancel", std::nullopt, false},
                WritesScene({kSceneDialogsAddNode, "Add Node Dialog: OK", std::nullopt, false}),
                WritesScene({kSceneDialogsAddComponent, "Add Component Dialog: Add", std::nullopt, false}),
                SavesOrTakesBack({kSceneDialogsNewNodeFile, "New Node File Dialog: OK", std::nullopt, false}),
                {kSceneDialogsCancel, "Scene Dialogs: Cancel", std::nullopt, false},
                InMenu({kViewScenes, "Scenes", std::nullopt, false}),
                {kSceneListOpened, "Scene: List Opened", std::nullopt, false},
                WritesScene({kSceneNew, "Scene: New", std::nullopt, false}),
                WritesScene({kSceneOpen, "Scene: Open", std::nullopt, false}),
                SavesOrTakesBack({kSceneOpenSave, "Scene: Save And Open", std::nullopt, false}),
                SavesOrTakesBack({kSceneOpenDiscard, "Scene: Discard And Open", std::nullopt, false}),
                {kSceneOpenCancel, "Scene: Cancel Open", std::nullopt, false},
                {kSceneDelete, "Scene: Delete", std::nullopt, false},
                WritesScene({kSceneDeleteConfirm, "Scene: Confirm Delete", std::nullopt, false}),
                {kSceneDeleteCancel, "Scene: Cancel Delete", std::nullopt, false},
                InMenu({kViewPoolStrings, "Pool Strings", std::nullopt, true}),
                {kPoolStringsRefresh, "Pool Strings: Refresh", std::nullopt, true},
                {kPoolStringsClearRecords, "Pool Strings: Clear Records", std::nullopt, true},
                {kFileQuit, "Quit", std::nullopt, true},
                {kFileRestart, "Restart Editor", std::nullopt, true},
            };
            static const Vector<EditorCommand> table = BuildTable(rows);
            return table;
        }

    }  // namespace

    StringView EditorCommandCategoryTitle(EditorCommandCategory category) {
        return EnumUtils<EditorCommandCategory>::ToString(category);
    }

    Optional<EditorCommandCategory> FindEditorCommandCategory(StringView name) {
        return EnumUtils<EditorCommandCategory>::Cast(name);
    }

    Span<const EditorCommand> GetEditorCommands() {
        const Vector<EditorCommand>& table = CommandTable();
        return {table.data(), table.size()};
    }

    const EditorCommand* FindEditorCommand(PoolString id) {
        for (const EditorCommand& command : CommandTable()) {
            if (command.id == id) {
                return &command;
            }
        }
        return nullptr;
    }

    const EditorCommand* FindEditorCommand(StringView id) {
        for (const EditorCommand& command : CommandTable()) {
            if (command.id.ToStringView() == id) {
                return &command;
            }
        }
        return nullptr;
    }

}  // namespace BECore
