#include "EditorLayoutWidget.h"

#include <Apps/AppManager.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/EditorLayoutWidget.gen.hpp>
#include <Widgets/AppDocuments/AppDocumentPanelsWidget.h>
#include <Widgets/EditorLayout/AppCardControl.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/EditorLayout/EditorConfig.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorPlayCommands.h>
#include <Widgets/EditorLayout/Find/FindJump.h>
#include <Widgets/EditorLayout/GitBranch.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/EditorLayout/PanelShell/PanelHeader.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/EditorLayout/SaveAllModel.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/AgentChangesControl.h>
#include <Widgets/Feedback/ProjectHistoryControl.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/PanelAssets/PanelRootControl.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        // The ids of the two modals; the visible title of the notice depends on what is kept, and "###" makes the id independent of it
        constexpr const char* kReloadNoticeId = "###reloadNotice";
        constexpr const char* kDiscardEditsId = "Discard My Edits###discardEdits";
        // The width of the text of a notice, in the height of the font
        constexpr float kNoticeWrapEm = 32.0f;
        // A field that is let go of commits in the next frame that draws it, which the panels after this widget do later than it: decide in the one after
        constexpr int kFramesForCommit = 2;
        // ImGui's own delay is too long for a page, which is reloaded without a clean exit that would write imgui.ini
        constexpr float kBrowserIniSavingSeconds = 1.0f;
        // A name of its own: the dock tree an older build left in imgui.ini under another name is never applied to the skeleton
        constexpr const char* kDockSpaceName = "PanelDock";
        constexpr StringView kNoPhoneLayoutToSave = "The Phone layout has no dock layout to save; switch to Desktop first";
        constexpr StringView kNoPanelPlaces = "The Phone layout has no places or pins for panels; switch to Desktop first";
        constexpr StringView kNoChatColumn = "There is no agent column here: chats need the Desktop layout and a terminal";
        /// What an older build kept the arrangement of its workspaces in; this one reads nothing of it and leaves it where it is
        constexpr StringView kOldWorkspacesFileName = "workspaces.json";
        constexpr const char* kDiscardEditsText = "Discard everything you changed in this page? The page reloads with the content it came with. Export Changes first if you want to keep them. The "
                                                  "editor's preferences, hotkeys and layouts stay.";
        constexpr const char* kDiscardEditsOnPhoneText = "Discard everything you changed and saved in this app? The app closes, and the next start shows the content it came with. The editor's "
                                                         "preferences, hotkeys and layouts stay.";

        /// The registry of the active game's editor tools; null when there is no game manager
        AppEditorTools* ActiveAppTools() {
            return AppManager::IsInstanceCreated() ? &AppManager::GetInstance().GetEditorTools() : nullptr;
        }

        /// A warning a person sees and the log keeps: why a panel command did nothing
        void RefusePanelCommand(StringView word) {
            LOG_WARNING("Editor: {}", word);
            EditorToastEvent::Emit(ToastLevel::Warning, word);
        }

        /// Where a `view.movePanel*` command sends its panel; nothing for another command
        Optional<PanelPlace> PlaceOfMoveCommand(PoolString id) {
            using namespace EditorCommandIds;
            static const struct {
                PoolString command;
                PanelPlace place;
            } kMoves[] = {
                {kViewMovePanelLeft, PanelPlace::Left},
                {kViewMovePanelBottom, PanelPlace::Bottom},
                {kViewMovePanelWindow, PanelPlace::Window},
                {kViewMovePanelRight, PanelPlace::Right},
            };
            for (const auto& move : kMoves) {
                if (id == move.command) {
                    return move.place;
                }
            }
            return std::nullopt;
        }

        /// The workspace a `workspace.*` command shows; nothing for another command
        Optional<WorkspaceId> WorkspaceOfCommand(PoolString id, const WorkspaceCatalog& catalog) {
            using namespace EditorCommandIds;
            if (const StringView text = id.ToStringView(); text.starts_with(kAppWorkspaceCommandPrefix)) {
                return catalog.Find(text.substr(kAppWorkspaceCommandPrefix.size()));
            }
            static const struct {
                PoolString command;
                WorkspaceId workspace;
            } kWorkspaces[] = {
                {kWorkspaceScene, EditorWorkspace::Scene},         {kWorkspaceUI, EditorWorkspace::UI},         {kWorkspaceAnimation, EditorWorkspace::Animation},
                {kWorkspaceProfiling, EditorWorkspace::Profiling}, {kWorkspaceAgents, EditorWorkspace::Agents}, {kWorkspaceChat, EditorWorkspace::Chat},
            };
            for (const auto& entry : kWorkspaces) {
                if (id == entry.command) {
                    return entry.workspace;
                }
            }
            return std::nullopt;
        }

        /// The workspace of a first start: what the product asks for, unless this host does not offer it (Agents and Chat in a browser)
        WorkspaceId FirstStartWorkspace(WorkspaceId wanted) {
            const auto offered = [](const auto command) { return IsEditorCommandAvailable(PoolString(command).ToStringView()); };
            if (wanted == EditorWorkspace::Agents && !offered(EditorCommandIds::kWorkspaceAgents)) {
                return EditorWorkspace::Scene;
            }
            if (wanted == EditorWorkspace::Chat && !offered(EditorCommandIds::kWorkspaceChat)) {
                return EditorWorkspace::Scene;
            }
            return wanted;
        }

        /// The choice a `view.layout*` command stands for; nothing for another command
        Optional<EditorLayoutChoice> LayoutChoiceOfCommand(PoolString id) {
            using namespace EditorCommandIds;
            if (id == kViewLayoutAuto) {
                return EditorLayoutChoice::Auto;
            }
            if (id == kViewLayoutDesktop) {
                return EditorLayoutChoice::Desktop;
            }
            if (id == kViewLayoutPhone) {
                return EditorLayoutChoice::Phone;
            }
            return std::nullopt;
        }

        /// ImGui reads its ini file in the first NewFrame. From one that cannot be read now it would take nothing and write that over the person's dock layout
        /// later, so ImGui gets no file then; true in that case
        bool DropUnreadableImGuiIni() {
            if (ImGui::GetCurrentContext() == nullptr || ImGui::GetIO().IniFilename == nullptr) {
                return false;
            }
            ImGuiIO& io = ImGui::GetIO();
            const UserFileRead ini = ReadUserFile(Path(io.IniFilename));
            if (ini.state != UserFileState::Unreadable) {
                return false;
            }
            LOG_WARNING("Editor: {}", ini.error);
            io.IniFilename = nullptr;
            return true;
        }

        /// Moves the cursor back over the gap ImGui leaves after an item, so the bars and the dock space touch
        void CloseItemGap() {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
        }

    }  // namespace

    EditorLayoutWidget::~EditorLayoutWidget() {
        if (_leaveGuard != 0) {
            // Still the Editor mode: the widgets go for a mode switch (or the exit), and a quit in Play has to be asked about all the same
            if (CoreManager::GetWidgetManager().GetMode() == RunMode::Editor) {
                SetPlayModeLeaveGuard();
            } else {
                CoreManager::GetLifecycle().RemoveLeaveGuard(_leaveGuard);
            }
        }
        if (_backHandler != 0) {
            CoreManager::GetLifecycle().RemoveBackHandler(_backHandler);
            CoreManager::GetLifecycle().RemoveBackHandler(_backGuard);
        }
        if (_commandControlRegistered) {
            UnregisterEditorCommandControl(CoreManager::GetControlService());
            UnregisterPanelRootControl(CoreManager::GetControlService());
            UnregisterAppCardControl(CoreManager::GetControlService());
            UnregisterAgentChangesControl(CoreManager::GetControlService());
            UnregisterProjectHistoryControl(CoreManager::GetControlService());
        }
        if (_settings) {
            _settings->Flush();
        }
        if (_dock) {
            _dock->Shutdown();
        }
        TouchHighlights::GetInstance().Reset();
        AgentChanges::GetInstance().Reset();
        ProjectHistorySession::GetInstance().Reset();
        SetActiveEditorLayout(DefaultEditorLayout());
        SetActiveImGuiSizeProfile(ImGuiSizeProfile::Pointer);
        ClearPhonePageArea();
        PlayPause& pause = CoreManager::GetPause();
        if (pause.IsPaused() && !CoreManager::GetControlService().IsManualClock()) {
            pause.SetPaused(false);
        }
        CoreManager::GetTime().SetTimeScale(Time::kNormalTimeScale);
    }

    bool EditorLayoutWidget::Initialize(IDeserializer& /*deserializer*/) {
        // Before ApplyPreferences: a paged layout keeps the name of the file to give it back to ImGui
        const bool iniDropped = DropUnreadableImGuiIni();
        const Path userDirectory = EditorUserDirectory();
        if (userDirectory.Empty()) {
            LOG_WARNING("Editor: there is no per-user folder, so preferences, hotkeys, layouts and workspaces are not stored");
        }
        const EditorConfig config = ReadEditorConfig();
        const Path layoutDirectory = EditorLayoutDirectory(config);
        if (!layoutDirectory.Empty()) {
            _layouts.emplace(layoutDirectory);
        }
        _startDocument.emplace(layoutDirectory, config.startDocument);
        WorkspaceCatalog catalog = ReadWorkspaceCatalog();
        // Only a declared workspace places a document's panel, so without one no kind is made here
        if (catalog.HasDeclared()) {
            const Vector<PoolString> documentPanels = FindDocumentPanelIds(CoreManager::GetConfigManager());
            catalog.SetDocumentPanels({documentPanels.data(), documentPanels.size()});
        }
        const WorkspaceId firstStart = FirstStartWorkspace(FindConfiguredWorkspace(config, catalog));
        _dock.emplace(layoutDirectory, std::move(catalog), firstStart);
        _appWorkspacesSlot = PanelSlots::GetInstance().Register(MainToolbar::kAppWorkspacesSlot, [] { MainToolbar::DrawAppWorkspaces(); });
        _sceneSwitcherSlot = PanelSlots::GetInstance().Register(MainToolbar::kSceneSwitcherSlot, [] { MainToolbar::DrawSceneSwitcher(); });
        _findFieldSlot = PanelSlots::GetInstance().Register(MainToolbar::kFindFieldSlot, [this] { _findField.Draw(_settings->GetHotkeys()); });
        _gameCommands.SetWorkspaces(_dock->GetCatalog().GetDeclared());
        // Before the first Update: an agent may list the commands between the two
        _gameCommands.Sync(ActiveAppTools());
        _settings.emplace(userDirectory);
        _settings->Load();
        // A `chat` layout of an older build reads as `auto`; saved at once, so that the old word is gone from the file
        if (_settings->TakeLegacyChatLayout()) {
            _settings->SavePreferences();
        }
        _autoLayout = config.layout;
        ApplyPreferences(_settings->GetPreferences());
        ApplyLayout();
        LOG_INFO("Editor layout: {}", EnumUtils<EditorLayoutKind>::ToString(GetActiveEditorLayout()));
        LOG_INFO("Editor workspace: {}", _dock->GetShownWorkspace().name.ToStringView());
        _statusBar.SetBranch(ReadGitBranch(EngineRepositoryStart()));
        _statusBar.StartHardwareMonitor();
        if (GetEditorHost() == EditorHostKind::Browser) {
            _browserInput.emplace(CoreManager::GetClipboard(), IsMacBrowserPage());
            ImGui::GetIO().IniSavingRate = kBrowserIniSavingSeconds;
            InstallPageLeaveGuard();
        }
        _reloadNoticePending = GetReloadNotice().Take(GetEditorHost());
        if (_reloadNoticePending) {
            const EditLayerState layerState = GetEditLayerState();
            ReloadNoticeContent notice = ReloadNoticeText(layerState);
            if (layerState == EditLayerState::Persistent) {
                EditLayerBase base = ReadEditLayerBase();
                if (base.state == EditLayerBaseState::Changed || base.state == EditLayerBaseState::Unknown) {
                    notice = BaseNoticeText(base.state);
                    _reloadNoticeOffersBase = true;
                    _reloadNoticeBaseText = std::move(base.text);
                }
            }
            _reloadNoticeLabel = Format("{}{}", notice.title, kReloadNoticeId);
            _reloadNoticeText = notice.text;
            if (_reloadNoticeOffersBase) {
                LOG_WARNING("Editor: {} {}", notice.text, _reloadNoticeBaseText);
            } else {
                LOG_INFO("Editor: {}", notice.text);
            }
        }

        _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*this);
        _toasts.Connect(CoreManager::GetControlService().Activity());
        if (iniDropped) {
            EditorToastEvent::Emit(ToastLevel::Warning, "imgui.ini cannot be read now, so this session neither reads nor saves the dock layout");
        }
        SayWorkspacesAreTabs(layoutDirectory);
        TouchHighlights::GetInstance().Connect(CoreManager::GetControlService().Touches());

        Subscribe<EditorCommandEvent, &EditorLayoutWidget::OnCommand>(this);
        Subscribe<ViewportPreviewChangedEvent, &EditorLayoutWidget::OnViewportPreviewChanged>(this);
        Subscribe<ViewportInputModeChangedEvent, &EditorLayoutWidget::OnViewportInputModeChanged>(this);
        Subscribe<ConsoleCommandSubmittedEvent, &EditorLayoutWidget::OnConsoleCommandSubmitted>(this);
        Subscribe<RecentFilesChangedEvent, &EditorLayoutWidget::OnRecentFilesChanged>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &EditorLayoutWidget::OnImGuiNewFrame>(this);
        _gameRunner.Connect();
        RegisterEditorCommandControl(
            CoreManager::GetControlService(), [this] { return _gameCommands.GetCommands(); },
            [] { return GetUnsavedEditIds(CoreManager::GetEditorDocuments(), CoreManager::GetSceneEditHistory().IsDirty()); },
            [this] { return _preferencesAnnounced; });  // set by the first Update, which also sets the panels
        RegisterPanelRootControl(CoreManager::GetControlService());
        RegisterAppCardControl(CoreManager::GetControlService(), CoreManager::GetConfigManager(), CoreManager::GetFileSystem(), [] { return ActiveAppTools(); });
        AgentChanges::GetInstance().Connect({&CoreManager::GetSceneEditHistory(), [] { return CoreManager::FindActiveScene(); }, &CoreManager::GetContentDocuments(),
                                             &CoreManager::GetControlService().FileTouches(),
                                             []() -> String { return MakeConfigDocument(CoreManager::GetConfigManager(), EditorDocumentKind::Scene, {}, false, ConfigNames::scene).path; },
                                             [this] { return _settings && _settings->GetPreferences().keepAgentChanges; }, [this](bool on) { SetKeepAgentChanges(on); }});
        RegisterAgentChangesControl(CoreManager::GetControlService(), AgentChanges::GetInstance());
        ProjectHistorySession::GetInstance().Connect(CoreManager::GetControlService(), CoreManager::GetFileSystem());
        RegisterProjectHistoryControl(CoreManager::GetControlService(), ProjectHistorySession::GetInstance());
        _commandControlRegistered = true;
        _backHandler = CoreManager::GetLifecycle().AddBackHandler([this] { return OnBack(EditorBackAction::ClosePopup); });
        // A guard, so that a script played with unsaved edits hears Back before the question
        _backGuard = CoreManager::GetLifecycle().AddBackGuard([this] { return OnBack(EditorBackAction::AskToQuit); });
        _leaveGuard = CoreManager::GetLifecycle().SetLeaveGuard([this](LeaveKind kind) { return OnLeaveRequest(kind); });
        if (TakeHeldQuit()) {
            // The session takes no Save of the scene while the editor shows the Play that the Play mode began
            if (CoreManager::GetSceneEditHistory().IsDirty()) {
                CoreManager::GetPlaySession().RequestStop();
            }
            // Held like typed text: asked once the panels made after this widget have registered their documents
            _heldLeave = EditorLeaveAction::Quit;
            _heldLeaveFrames = kFramesForCommit;
            CoreManager::GetFrameDemand().Request();
        }
        return true;
    }

    void EditorLayoutWidget::SayWorkspacesAreTabs(const Path& layoutDirectory) {
        if (layoutDirectory.Empty() || !GetFileInfo((layoutDirectory / kOldWorkspacesFileName).View()) || GetFileInfo((layoutDirectory / kPanelsFileName).View())) {
            return;
        }
        constexpr StringView kWord = "Workspaces are now tabs on the left; the old arrangement was not carried over, the file is kept";
        LOG_INFO("Editor: {}", kWord);
        EditorToastEvent::Emit(ToastLevel::Info, kWord);
        _dock->StoreModel();
    }

    void EditorLayoutWidget::ApplyPreferences(const EditorPreferences& preferences) {
        ImGui::GetStyle().FontScaleMain = preferences.fontScale;
        // Put in force by ApplyLayout: at once at start, else before the next ImGui::NewFrame
        _wantedLayout = ResolveEditorLayout(preferences.layout == EditorLayoutChoice::Auto ? _autoLayout : preferences.layout);
    }

    void EditorLayoutWidget::ApplyLayout() {
        SetActiveEditorLayout(_wantedLayout);
        _layoutSource.Set(_wantedLayout);
        ApplySizeProfile();
        _dock->SetPaged(IsPagedLayout(_wantedLayout));
    }

    void EditorLayoutWidget::ApplySizeProfile() {
        const EditorLayoutKind layout = GetActiveEditorLayout();
        // ImGuiWidget puts the profile in force before its NewFrame, the next one after this
        SetActiveImGuiSizeProfile(layout == EditorLayoutKind::Phone ? ImGuiSizeProfile::Touch : ImGuiSizeProfile::Pointer);
    }

    bool EditorLayoutWidget::OnBack(EditorBackAction stage) {
        const bool popupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        // Typed text is in no document yet, so the decision below would let the press through and lose it
        if (stage == EditorBackAction::AskToQuit && !popupOpen && !_leaveQuestion.IsAsking() && HoldForTypedText(EditorLeaveAction::Quit)) {
            return true;
        }
        const EditorBackAction action = DecideEditorBack(popupOpen, ShouldAskBeforeLeaving());
        if (action != stage) {
            return false;
        }
        _backAction = action;
        return true;
    }

    void EditorLayoutWidget::ApplyBack() {
        const Optional<EditorBackAction> action = std::exchange(_backAction, std::nullopt);
        if (!action) {
            return;
        }
        if (*action == EditorBackAction::AskToQuit) {
            _leaveQuestion.Ask(EditorLeaveAction::Quit);
            return;
        }
        DismissTopPopup();
    }

    bool EditorLayoutWidget::OnLeaveRequest(LeaveKind kind) {
        if (kind == LeaveKind::Quit && !CanAnswerQuitQuestion()) {
            return false;
        }
        // A second request leaves the question as it is: a repeated click must not lose edits
        if (_leaveQuestion.IsAsking()) {
            return true;
        }
        const EditorLeaveAction action = kind == LeaveKind::Quit ? EditorLeaveAction::Quit : EditorLeaveAction::SwitchMode;
        if (HoldForTypedText(action)) {
            return true;
        }
        if (!ShouldAskBeforeLeaving()) {
            return false;
        }
        _leaveQuestion.Ask(action);
        return true;
    }

    void EditorLayoutWidget::Leave(EditorLeaveAction action) {
        // `editor_command` has already refused over unsaved edits or was told to discard them, and a question would leave its client waiting
        if (CoreManager::GetControlService().IsInCall()) {
            RunLeave(action);
        } else if (!HoldForTypedText(action)) {
            if (ShouldAskBeforeLeaving()) {
                _leaveQuestion.Ask(action);
            } else {
                RunLeave(action);
            }
        }
    }

    bool EditorLayoutWidget::HoldForTypedText(EditorLeaveAction action) {
        if (_heldLeave) {
            return true;
        }
        if (!IsTypingIntoField()) {
            return false;
        }
        ImGui::ClearActiveID();
        _heldLeave = action;
        _heldLeaveFrames = kFramesForCommit;
        CoreManager::GetFrameDemand().Request();
        return true;
    }

    void EditorLayoutWidget::RunLeave(EditorLeaveAction action) {
        if (action == EditorLeaveAction::SwitchMode) {
            PlayOnTestValuesBeforeClientModeSwitch();
            CoreManager::GetWidgetManager().RequestToggle();
        } else {
            ApplicationEvents::EndEditorRequestEvent::Emit(action == EditorLeaveAction::Restart);
        }
    }

    void EditorLayoutWidget::DrawLeaveQuestion() {
        if (_heldLeave) {
            if (--_heldLeaveFrames > 0) {
                CoreManager::GetFrameDemand().Request();
            } else {
                Leave(*std::exchange(_heldLeave, std::nullopt));
            }
        }
        const Optional<EditorLeaveAnswer> answer = _leaveQuestion.Draw();
        if (!answer) {
            return;
        }
        // The quit leaves a page that stops and is reloaded by hand, which must not ask about the same edits again. Not after a restart, which can fail
        if (answer->discarded && answer->action == EditorLeaveAction::Quit && GetEditorHost() == EditorHostKind::Browser) {
            SetPageLeaveAllowed(true);
        }
        RunLeave(answer->action);
    }

    void EditorLayoutWidget::OnCommand(const EditorCommandEvent& event) {
        using namespace EditorCommandIds;
        if (event.commandId == kFileQuit) {
            Leave(EditorLeaveAction::Quit);
        } else if (event.commandId == kFileSaveAll) {
            SaveAllDocuments(CoreManager::GetEditorDocuments());
        } else if (event.commandId == kFileRestart) {
            if (IsEditorCommandAvailable(PoolString(kFileRestart).ToStringView())) {
                Leave(EditorLeaveAction::Restart);
            }
        } else if (event.commandId == kModeToggle) {
            Leave(EditorLeaveAction::SwitchMode);
        } else if (event.commandId == kViewResetLayout) {
            _dock->Reset();
        } else if (const Optional<EditorLayoutChoice> choice = LayoutChoiceOfCommand(event.commandId)) {
            ChooseLayout(*choice);
        } else if (const Optional<WorkspaceId> workspace = WorkspaceOfCommand(event.commandId, _dock->GetCatalog())) {
            _dock->ApplyPreset(*workspace);
        } else if (const Optional<PanelPlace> place = PlaceOfMoveCommand(event.commandId)) {
            RunPanelCommand(event.argument, [this, place](PoolString panel) { return _dock->Move(panel, *place); });
        } else if (event.commandId == kViewPinPanel || event.commandId == kViewUnpinPanel) {
            RunPanelCommand(event.argument, [this, &event](PoolString panel) { return _dock->SetPinned(panel, event.commandId == kViewPinPanel); });
        } else if (event.commandId == kViewAllPanels) {
            OpenAllPanels();
        } else if (event.commandId == kViewAgent) {
            ToggleChatColumn();
        } else if (event.commandId == kTerminalNewChat) {
            ShowChatColumn();
        } else if (event.commandId == kViewCommandPalette) {
            _palette.Open();
        } else if (event.commandId == kEditLayerExport) {
            if (IsEditorCommandAvailable(PoolString(kEditLayerExport).ToStringView())) {
                ExportEditLayerWithToast();
            }
        } else if (event.commandId == kEditLayerDiscard) {
            _discardOpenPending = IsEditorCommandAvailable(PoolString(kEditLayerDiscard).ToStringView());
        } else if (event.commandId == kHelpGetEditor) {
            if (IsEditorCommandAvailable(PoolString(kHelpGetEditor).ToStringView())) {
                OpenPlainEditorPage();
            }
        } else {
            RunEditorPlayCommand(event.commandId, event.argument);
        }
    }

    FindSources EditorLayoutWidget::GatherFindSources() {
        FindSources sources;
        sources.panels = GetPanelPlaces();
        sources.paged = IsPagedLayout(GetActiveEditorLayout());
        sources.commands = _gameCommands.GetCommands();
        sources.hotkeys = &_settings->GetHotkeys();
        sources.scenes = CoreManager::FindSceneManager();
        sources.playing = CoreManager::GetPlaySession().IsSaveBlocked();
        sources.remote = RemoteSessionRegistry::GetInstance().GetRemote() != nullptr;
        const Vector<String>& recent = _settings->GetPreferences().recentFiles;
        sources.recentFiles = {recent.data(), recent.size()};
        return sources;
    }

    void EditorLayoutWidget::ShowFoundPanel(PoolString panel) {
        for (const PanelListRow& row : GetPanelPlaces()) {
            if (row.id == panel) {
                ShowListedPanel(*_dock, row);
                return;
            }
        }
    }

    void EditorLayoutWidget::ToggleChatColumn() {
        if (!HasChatColumn()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoChatColumn);
            return;
        }
        _dock->SetChatShown(!_dock->GetModel().IsChatShown());
    }

    void EditorLayoutWidget::RunPanelCommand(StringView panel, FunctionRef<bool(PoolString)> change) {
        if (IsPagedLayout(GetActiveEditorLayout())) {
            RefusePanelCommand(kNoPanelPlaces);
            return;
        }
        // Found, never interned: the text may come from a client, and the pool frees nothing
        const Optional<PoolString> id = PoolString::Find(panel);
        if (!id || !change(*id)) {
            RefusePanelCommand(Format("'{}' is no panel that can be moved or pinned", ShownClientText(panel)));
        }
    }

    void EditorLayoutWidget::OpenAllPanels() {
        if (IsPagedLayout(GetActiveEditorLayout())) {
            RefusePanelCommand(kNoPanelPlaces);
            return;
        }
        _allPanels.Open();
    }

    void EditorLayoutWidget::ChooseLayout(EditorLayoutChoice choice) {
        EditorPreferences preferences = _settings->GetPreferences();
        preferences.layout = choice;
        _settings->SetPreferences(preferences);
        _settings->SavePreferences();
        NotifyPreferencesChanged();
    }

    void EditorLayoutWidget::SetKeepAgentChanges(bool keep) {
        EditorPreferences preferences = _settings->GetPreferences();
        preferences.keepAgentChanges = keep;
        _settings->SetPreferences(preferences);
        _settings->SavePreferences();
        NotifyPreferencesChanged();
    }

    void EditorLayoutWidget::OnViewportPreviewChanged(const ViewportPreviewChangedEvent& event) {
        // The viewport already shows this state, so the panels are not told again (no EditorPreferencesChangedEvent)
        EditorPreferences preferences = _settings->GetPreferences();
        preferences.viewportPreview = event.GetPreview();
        _settings->SetPreferences(preferences);
        _settings->SavePreferences();
    }

    void EditorLayoutWidget::OnViewportInputModeChanged(const ViewportInputModeChangedEvent& event) {
        // The viewport already shows this mode, so the panels are not told again (no EditorPreferencesChangedEvent)
        EditorPreferences preferences = _settings->GetPreferences();
        preferences.viewportInputMode = event.mode;
        _settings->SetPreferences(preferences);
        _settings->SavePreferences();
    }

    void EditorLayoutWidget::OnConsoleCommandSubmitted(const ConsoleCommandSubmittedEvent& event) {
        // The Console keeps its own history, so the panels are not told again (no EditorPreferencesChangedEvent)
        EditorPreferences preferences = _settings->GetPreferences();
        AddConsoleHistory(preferences, StringView(event.command.data(), event.command.size()));
        _settings->SetPreferences(preferences);
        _settings->SavePreferences();
    }

    void EditorLayoutWidget::OnRecentFilesChanged(const RecentFilesChangedEvent& event) {
        // The Asset Browser holds the list itself, so the panels are not told again (no EditorPreferencesChangedEvent)
        EditorPreferences preferences = _settings->GetPreferences();
        preferences.recentFiles = event.paths;
        _settings->SetPreferences(preferences);
        _settings->SavePreferences();
    }

    void EditorLayoutWidget::OnImGuiNewFrame() {
        // Between frames, so the dock keeps the screen of the layout that ends and shows the one that begins before any window is drawn in it
        if (_wantedLayout != GetActiveEditorLayout()) {
            ApplyLayout();
        }
        _dock->ApplyPending();
    }

    void EditorLayoutWidget::SyncPhonePages() {
        const EditorPanelRegistry& registry = EditorPanelRegistry::GetInstance();
        _openPanels.clear();
        for (const EditorPanelRegistry::Entry& entry : registry.GetEntries()) {
            // Of two panels of one id only the first counts
            if (registry.Find(entry.id) == entry.panel && entry.panel->IsOpen()) {
                _openPanels.push_back(entry.id);
            }
        }
        _phonePages.SetOpenPanels(Span<const PoolString>(_openPanels.data(), _openPanels.size()));
        SetPhonePageArea(_phonePages.GetCurrent(), IsPagedLayout(GetActiveEditorLayout()) ? MainToolbar::GetHeight() : 0.0f);
    }

    void EditorLayoutWidget::Update() {
        // Before the dock and the document's panels, so that the first frame shows them
        _startDocument->Update();
        // The control API and the manual clock change the game too
        _playModel = ReadEditorPlayModel();
        // A user file that could not be read or written is tried again; values read only now reach the panels as a change of the preferences
        const UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now();
        if (_settings->Retry(now)) {
            NotifyPreferencesChanged();
        }
        _dock->RetryFile(now);
        // Before the panels that draw them, which come after this widget
        TouchHighlights::GetInstance().Update(ImGui::GetIO().DeltaTime);
        AgentChanges::GetInstance().Update();
        ProjectHistorySession::GetInstance().Update();
        // Before the panels, which read the current page when they draw their windows
        SyncPhonePages();
        const bool paged = IsPagedLayout(GetActiveEditorLayout());

        // Cover the entire OS window work-area with a borderless, decoration-less host.
        ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(mainViewport->WorkPos);
        ImGui::SetNextWindowSize(mainViewport->WorkSize);
        ImGui::SetNextWindowViewport(mainViewport->ID);

        constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                               ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::Begin("##EditorRoot", nullptr, hostFlags);
        ImGui::PopStyleVar(3);

        if (paged) {
            DrawPagedBar();
        } else {
            MainToolbar::Draw();
        }
        CloseItemGap();
        DispatchEditorHotkeys(_settings->GetHotkeys());
        AppEditorTools* const gameTools = ActiveAppTools();
        _gameCommands.Sync(gameTools);
        _gameRunner.SetTools(gameTools);
        ApplyBack();
        if (const Optional<FindKey> chosen = _palette.Draw([this] { return GatherFindSources(); }, _gameCommands.GetVersion(), _findField.GetRect())) {
            JumpToFound(*chosen, [this](PoolString panel) { ShowFoundPanel(panel); });
        }
        _gameRunner.Draw();
        DrawReloadNotice();
        DrawDiscardEditsModal();
        DrawLeaveQuestion();

        if (!paged) {
            // It takes what the status bar leaves; the bars are children of the host, so no dock node can overlap them
            const float dockHeight = eastl::max(0.0f, ImGui::GetContentRegionAvail().y - StatusBar::GetHeight());
            const float railWidth = _rail.GetWidth();
            const float gap = ImGui::GetStyle().DockingSeparatorSize;
            const ImVec2 railPos = ImGui::GetCursorScreenPos();
            _rail.Draw(*_dock, dockHeight);
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(railPos.x + railWidth, railPos.y), ImVec2(railPos.x + railWidth + gap, railPos.y + dockHeight),
                                                      ImGui::GetColorU32(GetImGuiPalette().windowBg));
            ImGui::SameLine(0.0f, gap);
            _dock->Draw(ImGui::GetID(kDockSpaceName), ImVec2(eastl::max(0.0f, mainViewport->WorkSize.x - railWidth - gap), dockHeight));
            CloseItemGap();
            _statusBar.Draw();
            _allPanels.Draw(*_dock, gameTools, ImVec2(railPos.x + railWidth + gap, railPos.y), dockHeight);
        }

        ImGui::End();
        // After the host, so their windows dock into its space
        _appPanels.Draw(gameTools);
        _toasts.Draw(paged ? 0.0f : StatusBar::GetHeight());

        // The panels' Initialize ran before the first Update, so they are all registered and hear the stored preferences now
        bool preferencesChanged = !_preferencesAnnounced;
        if (!_preferencesAnnounced) {
            _dock->WarnOfUnknownPanels();
        }
        _preferencesAnnounced = true;
        if (_preferencesNotified) {
            _preferencesNotified = false;
            ApplyPreferences(_settings->GetPreferences());
            preferencesChanged = true;
        }
        if (preferencesChanged) {
            AnnouncePreferences();
        }
    }

    void EditorLayoutWidget::Draw() {}

    EditorSettings* EditorLayoutWidget::GetSettings() {
        return _settings ? &*_settings : nullptr;
    }

    LayoutStore* EditorLayoutWidget::GetLayouts() {
        return _layouts ? &*_layouts : nullptr;
    }

    const EditorPlayModel* EditorLayoutWidget::GetPlayModel() const {
        return &_playModel;
    }

    Optional<WorkspaceId> EditorLayoutWidget::GetActiveWorkspace() const {
        return _dock ? Optional<WorkspaceId>(WorkspaceId(_dock->GetModel().GetPreset())) : std::nullopt;
    }

    Span<const WorkspaceId> EditorLayoutWidget::GetAppWorkspaces() const {
        return _dock ? _dock->GetCatalog().GetDeclared() : Span<const WorkspaceId>();
    }

    Optional<bool> EditorLayoutWidget::FindPlacedPanelOpen(PoolString panel) const {
        return _dock ? _dock->FindPlacedPanelOpen(panel) : std::nullopt;
    }

    Optional<PanelPlace> EditorLayoutWidget::FindPanelColumn(PoolString panel) const {
        return _dock ? _dock->FindPanelColumn(panel) : std::nullopt;
    }

    bool EditorLayoutWidget::BringCoveredPanelToFront(PoolString panel) {
        return _dock && _dock->BringCoveredToFront(panel);
    }

    void EditorLayoutWidget::DrawPanelHeader(PoolString panel) {
        if (_dock && !IsPagedLayout(GetActiveEditorLayout())) {
            PanelHeader::Draw(_dock->GetModel(), panel);
        }
    }

    Span<const PanelListRow> EditorLayoutWidget::GetPanelPlaces() {
        if (!_dock) {
            return {};
        }
        _places.Update(_dock->SyncModel(), ActiveAppTools());
        return _places.GetRows();
    }

    const PanelShellModel* EditorLayoutWidget::GetPanelShellModel() {
        return _dock ? &_dock->SyncModel() : nullptr;
    }

    bool EditorLayoutWidget::HasChatColumn() const {
        // Without a maker of chats the column is there for the cards of what agents changed
        return (EditorChatWindows::GetInstance().HasSource() || AgentChanges::GetInstance().HasRows()) && !IsPagedLayout(GetActiveEditorLayout());
    }

    bool EditorLayoutWidget::IsChatColumnShown() const {
        return !_dock || _dock->GetModel().IsChatShown();
    }

    void EditorLayoutWidget::ShowChatColumn() {
        if (_dock) {
            _dock->SetChatShown(true);
        }
    }

    PhoneLayoutModel* EditorLayoutWidget::GetPhonePages() {
        return &_phonePages;
    }

    void EditorLayoutWidget::NotifyPreferencesChanged() {
        _preferencesNotified = true;
    }

    void EditorLayoutWidget::ExportEditLayerWithToast() {
        const EditLayerExportResult result = ExportEditLayer();
        if (result.ok) {
            LOG_INFO("{}", result.message);
        } else {
            LOG_WARNING("Export Changes: {}", result.message);
        }
        EditorToastEvent::Emit(result.ok ? ToastLevel::Success : ToastLevel::Error, result.message);
    }

    void EditorLayoutWidget::SetUrlOpener(UrlOpener opener) {
        _urlOpener = opener;
    }

    void EditorLayoutWidget::OpenPlainEditorPage() const {
        const String failure = _urlOpener(kPlainEditorPageUrl);
        if (!failure.empty()) {
            LOG_WARNING("Editor: {}", failure);
            EditorToastEvent::Emit(ToastLevel::Error, failure);
        }
    }

    void EditorLayoutWidget::DrawReloadNotice() {
        if (_reloadNoticeLabel.empty()) {
            return;  // the notice is due once per page load or start, and only with an edit layer
        }
        if (_reloadNoticePending) {
            _reloadNoticePending = false;
            ImGui::OpenPopup(kReloadNoticeId);
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ConstrainNextPopup();
        if (ImGui::BeginPopupModal(_reloadNoticeLabel.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::PushTextWrapPos(PhonePopupWrapPos(ImGui::GetFontSize() * kNoticeWrapEm));
            ImGui::TextUnformatted(_reloadNoticeText.data(), _reloadNoticeText.data() + _reloadNoticeText.size());
            if (_reloadNoticeOffersBase) {
                ImGui::Spacing();
                ImGui::TextUnformatted(_reloadNoticeBaseText.c_str());
            }
            ImGui::PopTextWrapPos();
            if (!_reloadNoticeOffersBase) {
                if (ImGui::Button("OK")) {
                    ImGui::CloseCurrentPopup();
                }
            } else {
                DrawBaseNoticeButtons();
            }
            if (TakeBackDismiss()) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void EditorLayoutWidget::DrawBaseNoticeButtons() {
        const bool canExport = IsEditorCommandAvailable(PoolString(EditorCommandIds::kEditLayerExport).ToStringView());
        const bool canDiscard = IsEditorCommandAvailable(PoolString(EditorCommandIds::kEditLayerDiscard).ToStringView());
        if (canExport) {
            // The window stays open: the export is what makes the discard safe, and the toast says it worked
            if (ImGui::Button("Export Changes")) {
                ExportEditLayerWithToast();
            }
            ImGui::SameLine();
        }
        if (canDiscard) {
            if (ImGui::Button("Discard My Edits")) {
                ImGui::CloseCurrentPopup();
                _discardOpenPending = true;  // the confirmation of DrawDiscardEditsModal follows in this Update
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("Keep Editing")) {
            ImGui::CloseCurrentPopup();
        }
    }

    void EditorLayoutWidget::DrawDiscardEditsModal() {
        if (_discardOpenPending) {
            _discardOpenPending = false;
            _discardError.clear();
            ImGui::OpenPopup(kDiscardEditsId);
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ConstrainNextPopup();
        if (!ImGui::BeginPopupModal(kDiscardEditsId, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            return;
        }
        if (_discardRunning) {
            // A page empties the layer, writes that to IndexedDB and reloads, so only a failure comes back to this window; a folder layer has answered already
            switch (ReadEditLayerDiscardState()) {
                case EditLayerDiscardState::Failed:
                    _discardRunning = false;
                    _discardError = ReadEditLayerDiscardError();
                    SetPageLeaveAllowed(false);  // the page stays, so what is unsaved is asked about again
                    break;
                case EditLayerDiscardState::Idle:
                    _discardRunning = false;
                    ImGui::CloseCurrentPopup();
                    // The app has the discarded files loaded; a page reloads itself
                    if (GetEditorHost() == EditorHostKind::Phone) {
                        ApplicationEvents::QuitEvent::Emit();
                    }
                    break;
                case EditLayerDiscardState::Running:
                    break;
            }
        }
        ImGui::PushTextWrapPos(PhonePopupWrapPos(ImGui::GetFontSize() * kNoticeWrapEm));
        if (_discardRunning) {
            ImGui::TextUnformatted("Discarding...");
        } else if (!_discardError.empty()) {
            ImGui::Text("The discard failed: %s", _discardError.c_str());
        } else {
            ImGui::TextUnformatted(GetEditorHost() == EditorHostKind::Phone ? kDiscardEditsOnPhoneText : kDiscardEditsText);
        }
        ImGui::PopTextWrapPos();
        if (!_discardRunning) {
            if (_discardError.empty() && ImGui::Button("Discard")) {
                _discardRunning = true;
                SetPageLeaveAllowed(true);  // first: a page that stores nothing reloads inside the request
                RequestEditLayerDiscard();
            }
            if (_discardError.empty()) {
                ImGui::SameLine();
            }
            if (ImGui::Button(_discardError.empty() ? "Cancel" : "Close") || TakeBackDismiss()) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    void EditorLayoutWidget::DrawPagedBar() {
        // The height the windows start under (SyncPhonePages). A bar wider than the screen is moved sideways by a finger's drag (ImGuiTouchInput) and draws no scrollbar
        constexpr ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, GetImGuiPalette().panelBg);
        const bool visible = ImGui::BeginChild("##PhoneBar", ImVec2(0.0f, MainToolbar::GetHeight()), ImGuiChildFlags_AlwaysUseWindowPadding, barFlags);
        ImGui::PopStyleColor();
        if (visible) {
            PanelBarsRegistry::Draw("PhoneBarPanel");
        }
        ImGui::EndChild();
    }

    void EditorLayoutWidget::AnnouncePreferences() const {
        const EditorPreferences& preferences = _settings->GetPreferences();
        EditorPreferencesChangedEvent::Emit(preferences.viewportGrid, preferences.viewportGridStep, preferences.viewportPreview, preferences.viewportInputMode, preferences.externalEditor,
                                            preferences.consoleHistory, preferences.recentFiles);
    }

    void EditorLayoutWidget::LoadLayout(StringView name) {
        if (!_layouts) {
            return;
        }
        const auto text = _layouts->Load(name);
        if (!text) {
            LOG_WARNING("Editor: cannot load layout '{}': {}", name, text.error().detail);
            return;
        }
        // ImGui reports no error for a bad ini and drops the dock tree before it reads one: keep the current layout instead
        if (!LooksLikeLayoutText(*text)) {
            LOG_WARNING("Editor: layout '{}' has no dock tree; the current layout stays", name);
            return;
        }
        if (!PanelShellModel::HasLayoutState(*text)) {
            constexpr StringView kRefused = "was saved before panels moved to tabs; nothing was applied";
            LOG_WARNING("Editor: layout '{}' {}", name, kRefused);
            EditorToastEvent::Emit(ToastLevel::Warning, Format("The layout '{}' {}", name, kRefused));
            return;
        }
        _dock->LoadLayout(*text);
    }

    std::expected<void, String> EditorLayoutWidget::SaveCurrentLayoutAs(StringView name) {
        StringView layout;
        if (IsPagedLayout(GetActiveEditorLayout())) {
            // The tree on screen is the merge of the windows of a paged layout, which is nobody's layout
            layout = _dock->GetDesktopLayout();
            if (layout.empty()) {
                return std::unexpected(String(kNoPhoneLayoutToSave));
            }
        } else {
            size_t size = 0;
            const char* text = ImGui::SaveIniSettingsToMemory(&size);
            // SaveIniSettingsToMemory cancels the pending write of imgui.ini
            ImGui::MarkIniSettingsDirty();
            layout = StringView(text, size);
        }
        const auto result = _layouts->Save(name, _dock->GetModel().AppendLayoutState(layout));
        if (!result) {
            LOG_ERROR("Editor: cannot save layout '{}': {}", name, result.error().detail);
            return std::unexpected(result.error().detail);
        }
        LOG_INFO("Editor: layout '{}' saved", name);
        return {};
    }

}  // namespace BECore
