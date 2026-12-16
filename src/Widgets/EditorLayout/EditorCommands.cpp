#include "EditorCommands.h"

#include <Generated/EditorCommands.gen.hpp>

namespace BECore {

    namespace {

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

        const Vector<EditorCommand>& CommandTable() {
            using namespace EditorCommandIds;
            static const Vector<EditorCommand> table = {
                {kFileQuit, "Quit", std::nullopt, true},
                {kProjectNew, "New Game", std::nullopt, true},
                {kProjectNewCreate, "New Game: Create", std::nullopt, false},
                {kProjectNewChooseFolder, "New Game: Choose Folder", std::nullopt, false},
                {kProjectNewCancel, "New Game: Cancel", std::nullopt, false},
                {kProjectOpen, "Open Project", std::nullopt, true},
                {kProjectOpenClose, "Open Project: Close", std::nullopt, false},
                {kHelpOpenRelease, "Open Release Page", std::nullopt, false},
                {kEditLayerExport, "Export Changes", std::nullopt, false},
                {kEditLayerDiscard, "Discard My Edits", std::nullopt, false},
                {kViewCommandPalette, "Command Palette", kCtrlP, true},
                {kViewPreferences, "Preferences", kCtrlComma, true},
                {kViewResetLayout, "Reset Layout", std::nullopt, true},
                {kViewSaveLayout, "Save Layout As", std::nullopt, true},
                {kViewLayoutAuto, "Layout: Auto", std::nullopt, false},
                {kViewLayoutDesktop, "Layout: Desktop", std::nullopt, false},
                {kViewLayoutPhone, "Layout: Phone", std::nullopt, false},
                {kViewLayoutChat, "Layout: Chat", std::nullopt, false},
                {kViewOpenEditor, "Open Editor", std::nullopt, false},
                {kPhoneOpen, "Phone: Open Page", std::nullopt, false},
                {kWorkspaceScene, "Workspace: Scene", std::nullopt, true},
                {kWorkspaceUI, "Workspace: UI", std::nullopt, true},
                {kWorkspaceAnimation, "Workspace: Animation", std::nullopt, true},
                {kWorkspaceProfiling, "Workspace: Profiling", std::nullopt, true},
                {kWorkspaceAgents, "Workspace: Agents", std::nullopt, true},
                {kEditUndo, "Undo", kCtrlZ, false, true, true},
                {kEditRedo, "Redo", kCtrlShiftZ, false, true, true},
                {kSceneSave, "Save Scene", kCtrlS, true},
                {kSceneEditorAddComponent, "Add Component", std::nullopt, false},
                {kSceneEditorRenameNode, "Apply Node Name", std::nullopt, false},
                {kSceneEditorSelectionBack, "Selection Back", kAltLeft, true},
                {kSceneEditorSelectionForward, "Selection Forward", kAltRight, true},
                {kConfigSave, "Save Config", kCtrlShiftS, true},
                {kTextureSave, "Save Texture", std::nullopt, true},
                {kGamePlay, "Play / Stop Game", std::nullopt, true},
                {kGamePause, "Pause / Resume Game", kF6, true},
                {kGameStep, "Step One Frame", kF7, true, true},
                {kGameTimeScale, "Game Speed", std::nullopt, false},
                {kViewportInputMode, "Toggle Viewport Input: Edit / Play", kF8, true},
                {kViewportToolTranslate, "Viewport Tool: Move", std::nullopt, true},
                {kViewportToolRotate, "Viewport Tool: Rotate", std::nullopt, true},
                {kViewportToolScale, "Viewport Tool: Scale", std::nullopt, true},
                {kViewportToolCollider, "Viewport Tool: Collider", std::nullopt, true},
                {kViewportGizmoSpace, "Viewport Gizmo: World / Local", std::nullopt, true},
                {kViewportSnap, "Viewport Snap: On / Off", std::nullopt, true},
                {kViewportFrameSelected, "Viewport: Frame Selection", std::nullopt, true},
                {kViewportCameraReset, "Viewport: Reset Camera", std::nullopt, true},
                {kViewportCapture, "Viewport: Save Image As PNG", kF9, true},
                {kModeToggle, "Switch Game and Editor", kCtrlShiftE, false},
                {kViewProfiler, "Profiler", kCtrlShiftP, false},
                {kProfilerTrace, "Profiler: Chrome Trace (record, restart, stop, write)", std::nullopt, true},
                {kProfilerSpikeLive, "Profiler: Back To The Live Frame", std::nullopt, true},
                {kProfilerSpikeClear, "Profiler: Clear Spikes", std::nullopt, true},
                {kProfilerResetZoneAllocs, "Profiler: Reset Allocations Per Zone", std::nullopt, true},
                {kViewConsole, "Console", kCtrlShiftL, true},
                {kViewTerminal, "Terminal", std::nullopt, true},
                {kTerminalRestart, "Terminal: Restart The Tab", std::nullopt, false},
                {kTerminalNewTab, "Terminal: New Tab", std::nullopt, false},
                {kTerminalCloseTab, "Terminal: Close Tab", std::nullopt, false},
                {kTerminalCloseConfirm, "Terminal: Close The Running Tab", std::nullopt, false},
                {kTerminalCloseCancel, "Terminal: Keep The Running Tab", std::nullopt, false},
                {kTerminalRenameApply, "Terminal: Apply The Tab Name", std::nullopt, false},
                {kTerminalRenameCancel, "Terminal: Cancel Renaming", std::nullopt, false},
                {kTerminalShowCalls, "Terminal: Show The Tab's Calls In The Console", std::nullopt, false},
                {kTerminalRevertTab, "Terminal: Revert What The Tab's Agent Changed", std::nullopt, false},
                {kTerminalSend, "Terminal: Send The Compose Field To The Program", std::nullopt, false},
                {kTerminalInsertNode, "Terminal: Insert The Selected Node's Path", std::nullopt, false},
                {kTerminalInsertAsset, "Terminal: Insert The Selected Asset's Path", std::nullopt, false},
                {kTerminalInsertContext, "Terminal: Insert The Editor Context", std::nullopt, false},
                {kTerminalFileTodo, "Terminal: File The Tab As A Todo Entry", std::nullopt, false},
                {kViewMcpConnect, "MCP", std::nullopt, true},
                {kMcpConnectStart, "MCP: Start The Server", std::nullopt, false},
                {kMcpConnectStop, "MCP: Stop The Server", std::nullopt, false},
                {kMcpConnectCopySetup, "MCP: Copy The Setup For An Agent", std::nullopt, false},
                {kMcpConnectRevoke, "MCP: Revoke A Client", std::nullopt, false},
                {kMcpConnectShowCalls, "MCP: Show A Client's Calls In The Console", std::nullopt, false},
                {kViewGame, "Game Panel", kCtrlShiftG, true},
                {kViewSceneEditor, "Scene Editor", std::nullopt, true},
                {kViewConfigEditor, "Config Editor", std::nullopt, true},
                {kViewFileChanges, "File Changes", std::nullopt, true},
                {kViewSpriteLibrary, "Sprite Library", std::nullopt, true},
                {kViewViewport, "Viewport", std::nullopt, true},
                {kViewShaders, "Shaders", std::nullopt, true},
                {kShadersOpen, "Shaders: Open File", std::nullopt, false},
                {kViewAssetBrowser, "Asset Browser", std::nullopt, true},
                {kViewGenerate, "Generate Art", std::nullopt, true},
                {kViewAttach, "Attach to a Running Game", std::nullopt, true},
                {kRemoteAttach, "Attach: Connect", std::nullopt, false},
                {kRemoteDetach, "Attach: Detach", std::nullopt, false},
                {kArtGenService, "Generate: Service (start, disconnect)", std::nullopt, false},
                {kArtGenSetup, "Generate: Setup (plan, install, start, stop, cancel, dismiss)", std::nullopt, false},
                {kArtGenPreset, "Generate: Preset (new, duplicate, save, saveAs, revert, resetSize, acceptDefaults, takeSlot, removeReference)", std::nullopt, false},
                {kArtGenSaveAsOpened, "Generate: Save Preset As Opened", std::nullopt, false},
                {kArtGenReference, "Generate: Reference (useFile, clear, useSprite, useShape)", std::nullopt, false},
                {kArtGenRun, "Generate: Run (generate, cancel)", std::nullopt, false},
                {kArtGenAccept, "Generate: Accept (image, sound)", std::nullopt, false},
                {kArtGenListen, "Generate: Listen As Accepted", std::nullopt, false},
                {kFileChangesRescan, "File Changes: Rescan", std::nullopt, true},
                {kFileChangesApplyAll, "File Changes: Apply All", std::nullopt, true},
                {kFileChangesApply, "File Changes: Apply One", std::nullopt, true},
                {kViewTodo, "Todo", std::nullopt, true},
                {kTodoSend, "Todo: Send Entry", std::nullopt, false},
                {kTodoSendNow, "Todo: Send Waiting Entry Now", std::nullopt, false},
                {kTodoEdit, "Todo: Edit Refused Entry", std::nullopt, false},
                {kTodoDiscard, "Todo: Discard Waiting Entry", std::nullopt, false},
                {kTodoImportLogin, "Todo: Sign In With The CLI's Login", std::nullopt, false},
                {kTodoRefresh, "Todo: Refresh", std::nullopt, false},
                {kTodoClearForm, "Todo: Clear Form", std::nullopt, false},
                {kTodoSignIn, "Todo: Sign In", std::nullopt, false},
                {kTodoSignInCancel, "Todo: Cancel Sign-In", std::nullopt, false},
                {kTodoEntriesSelect, "Todo: Select Entry", std::nullopt, false},
                {kTodoEntriesClearFilters, "Todo: Clear Entry Filters", std::nullopt, false},
                {kTodoEntriesOpenDashboard, "Todo: Open Dashboard", std::nullopt, false},
                {kTodoEntriesStartAgent, "Todo: Start An Agent On The Selected Entry", std::nullopt, false},
                {kTodoWorkersRefresh, "Todo: Refresh Workers", std::nullopt, false},
                {kAssetBrowserRescan, "Asset Browser: Rescan", std::nullopt, false},
                {kAssetBrowserDelete, "Asset Browser: Delete Asset", std::nullopt, false},
                {kAssetBrowserRename, "Asset Browser: Rename Asset", std::nullopt, false},
                {kAssetBrowserConfirm, "Asset Browser: Confirm Delete Or Rename", std::nullopt, false},
                {kAssetBrowserCancel, "Asset Browser: Cancel Delete Or Rename", std::nullopt, false},
                {kViewExport, "Export", std::nullopt, true},
                {kExportStart, "Export: Start", std::nullopt, false},
                {kExportCancel, "Export: Cancel", std::nullopt, false},
                {kExportOpenFolder, "Export: Open Folder", std::nullopt, false},
                {kExportRun, "Export: Run", std::nullopt, false},
                {kExportStop, "Export: Stop Server", std::nullopt, false},
                {kExportCheck, "Export: Check Assets", std::nullopt, false},
                {kViewActivity, "Activity", std::nullopt, true},
                {kActivityClear, "Activity: Clear", std::nullopt, false},
                {kActivitySelectNode, "Activity: Select Node", std::nullopt, false},
                {kViewAgentChat, "Agent Chat", std::nullopt, true},
                {kAgentChatSend, "Agent Chat: Send", std::nullopt, false},
                {kAgentChatStop, "Agent Chat: Stop", std::nullopt, false},
                {kAgentChatClear, "Agent Chat: Clear", std::nullopt, false},
                {kAgentChatService, "Agent Chat: Service (start, disconnect, start or stop MCP)", std::nullopt, false},
                {kAgentChatAttachSelection, "Agent Chat: Attach Selection", std::nullopt, false},
                {kAgentChatDropCitation, "Agent Chat: Drop Citation", std::nullopt, false},
                {kAgentChatRevert, "Agent Chat: Revert Turn", std::nullopt, false},
                {kAgentChatCopySetup, "Agent Chat: Copy Setup Line", std::nullopt, false},
                {kViewHistory, "History", std::nullopt, true},
                {kHistoryJump, "History: Jump To Step", std::nullopt, false},
                {kViewPhysics, "Physics", std::nullopt, true},
                {kPhysicsPause, "Physics: Pause Or Resume", std::nullopt, false},
                {kPhysicsStep, "Physics: Step", std::nullopt, false},
                {kViewParticleEditor, "Particle Editor", std::nullopt, true},
                {kParticlesPause, "Particles: Pause Or Resume Preview", std::nullopt, false},
                {kParticlesRestart, "Particles: Restart Preview", std::nullopt, false},
                {kParticlesBurst, "Particles: Burst", std::nullopt, false},
                {kParticlesApplyPreset, "Particles: Apply Preset", std::nullopt, false},
                {kParticlesSavePreset, "Particles: Save As Preset", std::nullopt, false},
                {kViewFieldHelp, "Field Help", std::nullopt, true},
                {kFieldHelpSelect, "Field Help: Select Field", std::nullopt, false},
                {kFieldHelpSave, "Field Help: Save", std::nullopt, false},
                {kFieldHelpRevert, "Field Help: Revert", std::nullopt, false},
                {kViewStringTable, "String Table", std::nullopt, true},
                {kStringTableSelect, "String Table: Select Key", std::nullopt, false},
                {kStringTableSave, "String Table: Save", std::nullopt, false},
                {kStringTableRevert, "String Table: Revert", std::nullopt, false},
                {kStringTableAddKey, "String Table: Add Key", std::nullopt, false},
                {kStringTableRenameKey, "String Table: Rename Key", std::nullopt, false},
                {kStringTableDeleteKey, "String Table: Delete Key", std::nullopt, false},
                {kStringTableDeleteConfirm, "String Table: Confirm Delete", std::nullopt, false},
                {kStringTableDeleteCancel, "String Table: Cancel Delete", std::nullopt, false},
                {kViewThemeEditor, "Theme Editor", std::nullopt, true},
                {kThemeEditorSave, "Theme Editor: Save", std::nullopt, false},
                {kThemeEditorRevert, "Theme Editor: Revert", std::nullopt, false},
                {kThemeEditorDuplicate, "Theme Editor: Duplicate Theme", std::nullopt, false},
                {kThemeEditorSetColor, "Theme Editor: Set Colour", std::nullopt, false},
                {kConsolePause, "Console: Pause / Resume", std::nullopt, true},
                {kConsoleClear, "Console: Clear Log", std::nullopt, true},
                {kConsoleClearOutput, "Console: Clear Output", std::nullopt, true},
                {kConsoleShowClient, "Console: Show Client Calls", std::nullopt, false},
                {kGamePanelReset, "Game Panel: Reset", std::nullopt, true},
                {kGamePanelPerform, "Game Panel: Perform", std::nullopt, true},
                {kGamePanelCall, "Game Panel: Call", std::nullopt, true},
                {kGamePanelCopyState, "Game Panel: Copy State", std::nullopt, true},
                {kConfigEditorSelect, "Config Editor: Select", std::nullopt, false},
                {kConfigEditorReload, "Config Editor: Reload", std::nullopt, false},
                {kConfigEditorReloadDiscard, "Config Editor: Discard And Reload", std::nullopt, false},
                {kConfigEditorReloadCancel, "Config Editor: Cancel Reload", std::nullopt, false},
                {kConfigEditorSwitchDiscard, "Config Editor: Discard And Switch", std::nullopt, false},
                {kConfigEditorSwitchCancel, "Config Editor: Cancel Switch", std::nullopt, false},
                {kSpriteLibraryRename, "Sprite Library: Rename", std::nullopt, false},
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
                {kSceneDialogsAddNode, "Add Node Dialog: OK", std::nullopt, false},
                {kSceneDialogsAddComponent, "Add Component Dialog: Add", std::nullopt, false},
                {kSceneDialogsCancel, "Scene Dialogs: Cancel", std::nullopt, false},
                {kViewPoolStrings, "Pool Strings", std::nullopt, true},
                {kPoolStringsRefresh, "Pool Strings: Refresh", std::nullopt, true},
                {kPoolStringsClearRecords, "Pool Strings: Clear Records", std::nullopt, true},
            };
            return table;
        }

    }  // namespace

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
