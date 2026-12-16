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

        constexpr EditorCommandCategory kCatFile = EditorCommandCategory::File;
        constexpr EditorCommandCategory kCatEdit = EditorCommandCategory::Edit;
        constexpr EditorCommandCategory kCatScene = EditorCommandCategory::Scene;
        constexpr EditorCommandCategory kCatAssets = EditorCommandCategory::Assets;
        constexpr EditorCommandCategory kCatGame = EditorCommandCategory::Game;
        constexpr EditorCommandCategory kCatAgents = EditorCommandCategory::Agents;
        constexpr EditorCommandCategory kCatBuild = EditorCommandCategory::Build;
        constexpr EditorCommandCategory kCatTools = EditorCommandCategory::Tools;
        constexpr EditorCommandCategory kCatView = EditorCommandCategory::View;

        /// Marks a row the menu of its category lists by itself
        EditorCommand InMenu(EditorCommand row) {
            row.inMenu = true;
            return row;
        }

        const Vector<EditorCommand>& CommandTable() {
            using namespace EditorCommandIds;
            static const Vector<EditorCommand> table = {
                {kFileQuit, kCatFile, "Quit", std::nullopt, true},
                {kProjectNew, kCatFile, "New Game", std::nullopt, true},
                {kProjectNewCreate, kCatFile, "New Game: Create", std::nullopt, false},
                {kProjectNewChooseFolder, kCatFile, "New Game: Choose Folder", std::nullopt, false},
                {kProjectNewCancel, kCatFile, "New Game: Cancel", std::nullopt, false},
                {kProjectOpen, kCatFile, "Open Project", std::nullopt, true},
                {kProjectOpenClose, kCatFile, "Open Project: Close", std::nullopt, false},
                {kHelpOpenRelease, kCatFile, "Open Release Page", std::nullopt, false},
                {kEditLayerExport, kCatFile, "Export Changes", std::nullopt, false},
                {kEditLayerDiscard, kCatFile, "Discard My Edits", std::nullopt, false},
                {kViewCommandPalette, kCatView, "Command Palette", kCtrlP, true},
                {kViewPreferences, kCatView, "Preferences", kCtrlComma, true},
                {kViewResetLayout, kCatView, "Reset Layout", std::nullopt, true},
                {kViewSaveLayout, kCatView, "Save Layout As", std::nullopt, true},
                {kViewLayoutAuto, kCatView, "Layout: Auto", std::nullopt, false},
                {kViewLayoutDesktop, kCatView, "Layout: Desktop", std::nullopt, false},
                {kViewLayoutPhone, kCatView, "Layout: Phone", std::nullopt, false},
                {kPhoneOpen, kCatView, "Phone: Open Page", std::nullopt, false},
                {kWorkspaceScene, kCatView, "Workspace: Scene", std::nullopt, true},
                {kWorkspaceUI, kCatView, "Workspace: UI", std::nullopt, true},
                {kWorkspaceAnimation, kCatView, "Workspace: Animation", std::nullopt, true},
                {kWorkspaceProfiling, kCatView, "Workspace: Profiling", std::nullopt, true},
                {kWorkspaceAgents, kCatView, "Workspace: Agents", std::nullopt, true},
                {kWorkspaceChat, kCatView, "Workspace: Chat", std::nullopt, true},
                {kEditUndo, kCatEdit, "Undo", kCtrlZ, false, true, true},
                {kEditRedo, kCatEdit, "Redo", kCtrlShiftZ, false, true, true},
                InMenu({kSceneSave, kCatScene, "Save Scene", kCtrlS, true}),
                {kSceneEditorAddComponent, kCatScene, "Add Component", std::nullopt, false},
                {kSceneEditorRenameNode, kCatScene, "Apply Node Name", std::nullopt, false},
                {kSceneEditorSelectionBack, kCatScene, "Selection Back", kAltLeft, true},
                {kSceneEditorSelectionForward, kCatScene, "Selection Forward", kAltRight, true},
                {kConfigSave, kCatAssets, "Save Config", kCtrlShiftS, true},
                {kTextureSave, kCatAssets, "Save Texture", std::nullopt, true},
                {kGamePlay, kCatGame, "Play / Stop Game", std::nullopt, true},
                {kGamePause, kCatGame, "Pause / Resume Game", kF6, true},
                {kGameStep, kCatGame, "Step One Frame", kF7, true, true},
                {kGameTimeScale, kCatGame, "Game Speed", std::nullopt, false},
                {kViewportInputMode, kCatScene, "Toggle Viewport Input: Edit / Play", kF8, true},
                {kViewportToolTranslate, kCatScene, "Viewport Tool: Move", std::nullopt, true},
                {kViewportToolRotate, kCatScene, "Viewport Tool: Rotate", std::nullopt, true},
                {kViewportToolScale, kCatScene, "Viewport Tool: Scale", std::nullopt, true},
                {kViewportToolCollider, kCatScene, "Viewport Tool: Collider", std::nullopt, true},
                {kViewportGizmoSpace, kCatScene, "Viewport Gizmo: World / Local", std::nullopt, true},
                {kViewportSnap, kCatScene, "Viewport Snap: On / Off", std::nullopt, true},
                {kViewportFrameSelected, kCatScene, "Viewport: Frame Selection", std::nullopt, true},
                {kViewportCameraReset, kCatScene, "Viewport: Reset Camera", std::nullopt, true},
                {kViewportCapture, kCatScene, "Viewport: Save Image As PNG", kF9, true},
                {kModeToggle, kCatView, "Switch Game and Editor", kCtrlShiftE, false},
                InMenu({kViewProfiler, kCatTools, "Profiler", kCtrlShiftP, false}),
                {kProfilerTrace, kCatTools, "Profiler: Chrome Trace (record, restart, stop, write)", std::nullopt, true},
                {kProfilerSpikeLive, kCatTools, "Profiler: Back To The Live Frame", std::nullopt, true},
                {kProfilerSpikeClear, kCatTools, "Profiler: Clear Spikes", std::nullopt, true},
                {kProfilerResetZoneAllocs, kCatTools, "Profiler: Reset Allocations Per Zone", std::nullopt, true},
                InMenu({kViewConsole, kCatTools, "Console", kCtrlShiftL, true}),
                {kTerminalCloseConfirm, kCatAgents, "Chat: Close The Running Chat", std::nullopt, false},
                {kTerminalCloseCancel, kCatAgents, "Chat: Keep The Running Chat", std::nullopt, false},
                {kTerminalShowCalls, kCatAgents, "Chat: Show The Chat's Calls In The Console", std::nullopt, false},
                {kTerminalRevertTab, kCatAgents, "Chat: Revert What The Chat's Agent Changed", std::nullopt, false},
                {kTerminalSend, kCatAgents, "Chat: Send The Compose Field To The Program", std::nullopt, false},
                {kTerminalInsertNode, kCatAgents, "Chat: Insert The Selected Node's Path", std::nullopt, false},
                {kTerminalInsertAsset, kCatAgents, "Chat: Insert The Selected Asset's Path", std::nullopt, false},
                {kTerminalInsertContext, kCatAgents, "Chat: Insert The Editor Context", std::nullopt, false},
                {kTerminalFileTodo, kCatAgents, "Chat: File The Chat As A Todo Entry", std::nullopt, false},
                {kTerminalBegin, kCatAgents, "Chat: Begin With The MCP", std::nullopt, false},
                InMenu({kTerminalNewChat, kCatAgents, "New Chat...", std::nullopt, false}),
                {kTerminalStartChat, kCatAgents, "Chat: Start The Chosen Program", std::nullopt, false},
                {kTerminalNewChatCancel, kCatAgents, "Chat: Cancel The New Chat Dialog", std::nullopt, false},
                InMenu({kViewMcpConnect, kCatAgents, "MCP", std::nullopt, true}),
                {kMcpConnectStart, kCatAgents, "MCP: Start The Server", std::nullopt, false},
                {kMcpConnectStop, kCatAgents, "MCP: Stop The Server", std::nullopt, false},
                {kMcpConnectCopySetup, kCatAgents, "MCP: Copy The Setup For An Agent", std::nullopt, false},
                {kMcpConnectRevoke, kCatAgents, "MCP: Revoke A Client", std::nullopt, false},
                {kMcpConnectShowCalls, kCatAgents, "MCP: Show A Client's Calls In The Console", std::nullopt, false},
                InMenu({kViewGame, kCatGame, "Game Panel", kCtrlShiftG, true}),
                InMenu({kViewSceneEditor, kCatScene, "Scene Editor", std::nullopt, true}),
                InMenu({kViewConfigEditor, kCatAssets, "Config Editor", std::nullopt, true}),
                InMenu({kViewFileChanges, kCatAssets, "File Changes", std::nullopt, true}),
                InMenu({kViewSpriteLibrary, kCatAssets, "Sprite Library", std::nullopt, true}),
                InMenu({kViewViewport, kCatScene, "Viewport", std::nullopt, true}),
                InMenu({kViewShaders, kCatAssets, "Shaders", std::nullopt, true}),
                {kShadersOpen, kCatAssets, "Shaders: Open File", std::nullopt, false},
                InMenu({kViewAssetBrowser, kCatAssets, "Asset Browser", std::nullopt, true}),
                InMenu({kViewGenerate, kCatAssets, "Generate Art", std::nullopt, true}),
                InMenu({kViewAttach, kCatGame, "Attach to a Running Game", std::nullopt, true}),
                {kRemoteAttach, kCatGame, "Attach: Connect", std::nullopt, false},
                {kRemoteDetach, kCatGame, "Attach: Detach", std::nullopt, false},
                {kArtGenService, kCatAssets, "Generate: Service (start, disconnect)", std::nullopt, false},
                {kArtGenSetup, kCatAssets, "Generate: Setup (plan, install, start, stop, cancel, dismiss)", std::nullopt, false},
                {kArtGenPreset, kCatAssets, "Generate: Preset (new, duplicate, save, saveAs, revert, resetSize, acceptDefaults, takeSlot, removeReference)", std::nullopt, false},
                {kArtGenSaveAsOpened, kCatAssets, "Generate: Save Preset As Opened", std::nullopt, false},
                {kArtGenReference, kCatAssets, "Generate: Reference (useFile, clear, useSprite, useShape)", std::nullopt, false},
                {kArtGenRun, kCatAssets, "Generate: Run (generate, cancel)", std::nullopt, false},
                {kArtGenAccept, kCatAssets, "Generate: Accept (image, sound)", std::nullopt, false},
                {kArtGenListen, kCatAssets, "Generate: Listen As Accepted", std::nullopt, false},
                {kFileChangesRescan, kCatAssets, "File Changes: Rescan", std::nullopt, true},
                {kFileChangesApplyAll, kCatAssets, "File Changes: Apply All", std::nullopt, true},
                {kFileChangesApply, kCatAssets, "File Changes: Apply One", std::nullopt, true},
                InMenu({kViewTodo, kCatAgents, "Todo", std::nullopt, true}),
                {kTodoSend, kCatAgents, "Todo: Send Entry", std::nullopt, false},
                {kTodoSendNow, kCatAgents, "Todo: Send Waiting Entry Now", std::nullopt, false},
                {kTodoEdit, kCatAgents, "Todo: Edit Refused Entry", std::nullopt, false},
                {kTodoDiscard, kCatAgents, "Todo: Discard Waiting Entry", std::nullopt, false},
                {kTodoImportLogin, kCatAgents, "Todo: Sign In With The CLI's Login", std::nullopt, false},
                {kTodoRefresh, kCatAgents, "Todo: Refresh", std::nullopt, false},
                {kTodoClearForm, kCatAgents, "Todo: Clear Form", std::nullopt, false},
                {kTodoSignIn, kCatAgents, "Todo: Sign In", std::nullopt, false},
                {kTodoSignInCancel, kCatAgents, "Todo: Cancel Sign-In", std::nullopt, false},
                {kTodoEntriesSelect, kCatAgents, "Todo: Select Entry", std::nullopt, false},
                {kTodoEntriesClearFilters, kCatAgents, "Todo: Clear Entry Filters", std::nullopt, false},
                {kTodoEntriesOpenDashboard, kCatAgents, "Todo: Open Dashboard", std::nullopt, false},
                {kTodoEntriesStartAgent, kCatAgents, "Todo: Start An Agent On The Selected Entry", std::nullopt, false},
                {kTodoWorkersRefresh, kCatAgents, "Todo: Refresh Workers", std::nullopt, false},
                {kAssetBrowserRescan, kCatAssets, "Asset Browser: Rescan", std::nullopt, false},
                {kAssetBrowserDelete, kCatAssets, "Asset Browser: Delete Asset", std::nullopt, false},
                {kAssetBrowserRename, kCatAssets, "Asset Browser: Rename Asset", std::nullopt, false},
                {kAssetBrowserConfirm, kCatAssets, "Asset Browser: Confirm Delete Or Rename", std::nullopt, false},
                {kAssetBrowserCancel, kCatAssets, "Asset Browser: Cancel Delete Or Rename", std::nullopt, false},
                InMenu({kViewExport, kCatBuild, "Export", std::nullopt, true}),
                {kExportStart, kCatBuild, "Export: Start", std::nullopt, false},
                {kExportCancel, kCatBuild, "Export: Cancel", std::nullopt, false},
                {kExportOpenFolder, kCatBuild, "Export: Open Folder", std::nullopt, false},
                {kExportRun, kCatBuild, "Export: Run", std::nullopt, false},
                {kExportStop, kCatBuild, "Export: Stop Server", std::nullopt, false},
                {kExportCheck, kCatBuild, "Export: Check Assets", std::nullopt, false},
                InMenu({kViewActivity, kCatAgents, "Activity", std::nullopt, true}),
                {kActivityClear, kCatAgents, "Activity: Clear", std::nullopt, false},
                {kActivitySelectNode, kCatAgents, "Activity: Select Node", std::nullopt, false},
                {kViewHistory, kCatEdit, "History", std::nullopt, true},
                {kHistoryJump, kCatEdit, "History: Jump To Step", std::nullopt, false},
                InMenu({kViewPhysics, kCatGame, "Physics", std::nullopt, true}),
                {kPhysicsPause, kCatGame, "Physics: Pause Or Resume", std::nullopt, false},
                {kPhysicsStep, kCatGame, "Physics: Step", std::nullopt, false},
                InMenu({kViewParticleEditor, kCatScene, "Particle Editor", std::nullopt, true}),
                {kParticlesPause, kCatScene, "Particles: Pause Or Resume Preview", std::nullopt, false},
                {kParticlesRestart, kCatScene, "Particles: Restart Preview", std::nullopt, false},
                {kParticlesBurst, kCatScene, "Particles: Burst", std::nullopt, false},
                {kParticlesApplyPreset, kCatScene, "Particles: Apply Preset", std::nullopt, false},
                {kParticlesSavePreset, kCatScene, "Particles: Save As Preset", std::nullopt, false},
                InMenu({kViewFieldHelp, kCatTools, "Field Help", std::nullopt, true}),
                {kFieldHelpSelect, kCatTools, "Field Help: Select Field", std::nullopt, false},
                {kFieldHelpSave, kCatTools, "Field Help: Save", std::nullopt, false},
                {kFieldHelpRevert, kCatTools, "Field Help: Revert", std::nullopt, false},
                InMenu({kViewStringTable, kCatAssets, "String Table", std::nullopt, true}),
                {kStringTableSelect, kCatAssets, "String Table: Select Key", std::nullopt, false},
                {kStringTableSave, kCatAssets, "String Table: Save", std::nullopt, false},
                {kStringTableRevert, kCatAssets, "String Table: Revert", std::nullopt, false},
                {kStringTableAddKey, kCatAssets, "String Table: Add Key", std::nullopt, false},
                {kStringTableRenameKey, kCatAssets, "String Table: Rename Key", std::nullopt, false},
                {kStringTableDeleteKey, kCatAssets, "String Table: Delete Key", std::nullopt, false},
                {kStringTableDeleteConfirm, kCatAssets, "String Table: Confirm Delete", std::nullopt, false},
                {kStringTableDeleteCancel, kCatAssets, "String Table: Cancel Delete", std::nullopt, false},
                InMenu({kViewThemeEditor, kCatAssets, "Theme Editor", std::nullopt, true}),
                {kThemeEditorSave, kCatAssets, "Theme Editor: Save", std::nullopt, false},
                {kThemeEditorRevert, kCatAssets, "Theme Editor: Revert", std::nullopt, false},
                {kThemeEditorDuplicate, kCatAssets, "Theme Editor: Duplicate Theme", std::nullopt, false},
                {kThemeEditorSetColor, kCatAssets, "Theme Editor: Set Colour", std::nullopt, false},
                {kConsolePause, kCatTools, "Console: Pause / Resume", std::nullopt, true},
                {kConsoleClear, kCatTools, "Console: Clear Log", std::nullopt, true},
                {kConsoleClearOutput, kCatTools, "Console: Clear Output", std::nullopt, true},
                {kConsoleShowClient, kCatTools, "Console: Show Client Calls", std::nullopt, false},
                {kGamePanelReset, kCatGame, "Game Panel: Reset", std::nullopt, true},
                {kGamePanelPerform, kCatGame, "Game Panel: Perform", std::nullopt, true},
                {kGamePanelCall, kCatGame, "Game Panel: Call", std::nullopt, true},
                {kGamePanelCopyState, kCatGame, "Game Panel: Copy State", std::nullopt, true},
                {kConfigEditorSelect, kCatAssets, "Config Editor: Select", std::nullopt, false},
                {kConfigEditorReload, kCatAssets, "Config Editor: Reload", std::nullopt, false},
                {kConfigEditorReloadDiscard, kCatAssets, "Config Editor: Discard And Reload", std::nullopt, false},
                {kConfigEditorReloadCancel, kCatAssets, "Config Editor: Cancel Reload", std::nullopt, false},
                {kConfigEditorSwitchDiscard, kCatAssets, "Config Editor: Discard And Switch", std::nullopt, false},
                {kConfigEditorSwitchCancel, kCatAssets, "Config Editor: Cancel Switch", std::nullopt, false},
                {kSpriteLibraryRename, kCatAssets, "Sprite Library: Rename", std::nullopt, false},
                {kSpriteLibraryRescan, kCatAssets, "Sprite Library: Rescan Textures", std::nullopt, false},
                {kSpriteLibraryAdd, kCatAssets, "Sprite Library: Add Sprite", std::nullopt, false},
                {kSpriteLibraryDelete, kCatAssets, "Sprite Library: Delete Sprite", std::nullopt, false},
                {kSpriteLibraryDropAccept, kCatAssets, "Sprite Library: Accept Dropped Variant", std::nullopt, false},
                {kSpriteLibraryDropCancel, kCatAssets, "Sprite Library: Cancel Dropped Variant", std::nullopt, false},
                {kSpriteLibrarySliceFindIslands, kCatAssets, "Sprite Library: Find Islands", std::nullopt, false},
                {kSpriteLibrarySliceAdd, kCatAssets, "Sprite Library: Add Sliced Sprites", std::nullopt, false},
                {kSpriteLibraryAtlasName, kCatAssets, "Sprite Library: Set Atlas Group", std::nullopt, false},
                {kSpriteLibraryPack, kCatAssets, "Sprite Library: Pack Atlas", std::nullopt, false},
                {kSpriteLibraryUnpack, kCatAssets, "Sprite Library: Unpack Atlas", std::nullopt, false},
                {kPreferencesCommit, kCatView, "Preferences: Save", std::nullopt, false},
                {kPreferencesRebind, kCatView, "Preferences: Rebind Shortcut", std::nullopt, false},
                {kPreferencesClear, kCatView, "Preferences: Clear Shortcut", std::nullopt, false},
                {kPreferencesReset, kCatView, "Preferences: Reset Shortcut", std::nullopt, false},
                {kPreferencesResetAll, kCatView, "Preferences: Reset All Shortcuts", std::nullopt, false},
                {kPreferencesSwap, kCatView, "Preferences: Swap Shortcut", std::nullopt, false},
                {kPreferencesCancelRebind, kCatView, "Preferences: Cancel Rebind", std::nullopt, false},
                {kLayoutsMenuOpened, kCatView, "Rescan Saved Layouts", std::nullopt, false},
                {kLayoutsLoad, kCatView, "Load Saved Layout", std::nullopt, false},
                {kLayoutsDelete, kCatView, "Delete Saved Layout", std::nullopt, false},
                {kLayoutsSaveDialogSave, kCatView, "Save Layout Dialog: Save", std::nullopt, false},
                {kLayoutsSaveDialogEnter, kCatView, "Save Layout Dialog: Enter", std::nullopt, false},
                {kLayoutsSaveDialogCancel, kCatView, "Save Layout Dialog: Cancel", std::nullopt, false},
                {kSceneDialogsAddNode, kCatScene, "Add Node Dialog: OK", std::nullopt, false},
                {kSceneDialogsAddComponent, kCatScene, "Add Component Dialog: Add", std::nullopt, false},
                {kSceneDialogsCancel, kCatScene, "Scene Dialogs: Cancel", std::nullopt, false},
                InMenu({kViewPoolStrings, kCatTools, "Pool Strings", std::nullopt, true}),
                {kPoolStringsRefresh, kCatTools, "Pool Strings: Refresh", std::nullopt, true},
                {kPoolStringsClearRecords, kCatTools, "Pool Strings: Clear Records", std::nullopt, true},
            };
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
