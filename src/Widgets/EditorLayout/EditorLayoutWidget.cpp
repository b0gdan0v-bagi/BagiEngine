#include "EditorLayoutWidget.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Time/GamePause.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Games/GameManager.h>
#include <Generated/EditorConfig.gen.hpp>
#include <Generated/EditorLayoutWidget.gen.hpp>
#include <Widgets/EditorLayout/EditorConfig.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorPlayCommands.h>
#include <Widgets/EditorLayout/GitBranch.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/ImGuiLayoutText.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kMainMenuAsset = "MainMenuPanel";
        constexpr auto kEditorConfigName = "EditorConfig"_intern;

        // The ids of the two modals; the visible title of the notice depends on what is kept, and "###" makes the id independent of it
        constexpr const char* kReloadNoticeId = "###reloadNotice";
        constexpr const char* kDiscardEditsId = "Discard My Edits###discardEdits";
        // The width of the text of a notice, in the height of the font
        constexpr float kNoticeWrapEm = 32.0f;
        // ImGui's own delay is too long for a page, which is reloaded without a clean exit that would write imgui.ini
        constexpr float kBrowserIniSavingSeconds = 1.0f;
        constexpr StringView kNoPhoneLayoutToSave = "The Phone layout has no dock layout to save; switch to Desktop first";
        constexpr StringView kNoChatLayoutToSave = "The Chat layout has no dock layout to save; switch to Desktop first";
        constexpr const char* kDiscardEditsText = "Discard everything you changed in this page? The page reloads with the content it came with. Export Changes first if you want to keep them. The "
                                                  "editor's preferences, hotkeys and layouts stay.";

        /// Where the search for the engine's repository starts: the folder above the lowest layer of the `config` mount (the engine's own
        /// content), else the working directory
        Path BranchSearchStart() {
            const auto layers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::config);
            if (!layers.empty() && !layers.front().Parent().Empty()) {
                return layers.front().Parent();
            }
            const std::expected<String, String> current = CurrentDirectory();
            return current ? Path(*current) : Path();
        }

        EditorConfig ReadEditorConfig() {
            EditorConfig config;
            const PoolString name = kEditorConfigName;
            if (const auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(name)) {
                config.Deserialize(*deserializer);
                deserializer->FinishLoad();
                LogDeserializeErrors(name.ToStringView(), *deserializer);
            }
            return config;
        }

        /// The registry of the active game's editor tools; null when there is no game manager
        GameEditorTools* ActiveGameTools() {
            return GameManager::IsInstanceCreated() ? &GameManager::GetInstance().GetEditorTools() : nullptr;
        }

        /// The workspace a `workspace.*` command shows; nothing for another command
        Optional<EditorWorkspace> WorkspaceOfCommand(PoolString id) {
            using namespace EditorCommandIds;
            if (id == kWorkspaceScene) {
                return EditorWorkspace::Scene;
            }
            if (id == kWorkspaceUI) {
                return EditorWorkspace::UI;
            }
            if (id == kWorkspaceAnimation) {
                return EditorWorkspace::Animation;
            }
            if (id == kWorkspaceProfiling) {
                return EditorWorkspace::Profiling;
            }
            return std::nullopt;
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
            if (id == kViewLayoutChat) {
                return EditorLayoutChoice::Chat;
            }
            return std::nullopt;
        }

        /// Moves the cursor back over the gap ImGui leaves after an item, so the bars and the dock space touch
        void CloseItemGap() {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
        }

    }  // namespace

    EditorLayoutWidget::~EditorLayoutWidget() {
        // ImGuiWidget is created first, so it dies after this widget and the context is alive
        if (_workspaces && ImGui::GetCurrentContext() != nullptr) {
            _workspaces->Shutdown();
        }
        TouchHighlights::GetInstance().Reset();
        SetActiveEditorLayout(DefaultEditorLayout());
        SetActiveImGuiSizeProfile(ImGuiSizeProfile::Pointer);
        ClearPhonePageArea();
        GamePause& pause = CoreManager::GetPause();
        if (pause.IsPaused() && !CoreManager::GetControlService().IsManualClock()) {
            pause.SetPaused(false);
        }
        CoreManager::GetTime().SetTimeScale(Time::kNormalTimeScale);
    }

    bool EditorLayoutWidget::Initialize(IDeserializer& /*deserializer*/) {
        const Path userDirectory = EditorUserDirectory();
        if (userDirectory.Empty()) {
            LOG_WARNING("Editor: there is no per-user folder, so preferences, hotkeys, layouts and workspaces are not stored");
        } else {
            _layouts.emplace(userDirectory);
        }
        _workspaces.emplace(userDirectory);
        _settings.emplace(userDirectory);
        _settings->Load();
        _autoLayout = ReadEditorConfig().layout;
        ApplyPreferences(_settings->GetPreferences());
        ApplyLayout();
        LOG_INFO("Editor layout: {}", EnumUtils<EditorLayoutKind>::ToString(GetActiveEditorLayout()));
        _statusBar.SetBranch(ReadGitBranch(BranchSearchStart()));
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
        TouchHighlights::GetInstance().Connect(CoreManager::GetControlService().Touches());

        Subscribe<EditorCommandEvent, &EditorLayoutWidget::OnCommand>(this);
        Subscribe<ViewportPreviewChangedEvent, &EditorLayoutWidget::OnViewportPreviewChanged>(this);
        Subscribe<ViewportInputModeChangedEvent, &EditorLayoutWidget::OnViewportInputModeChanged>(this);
        Subscribe<ConsoleCommandSubmittedEvent, &EditorLayoutWidget::OnConsoleCommandSubmitted>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &EditorLayoutWidget::OnImGuiNewFrame>(this);
        _gameRunner.Connect();
        return true;
    }

    void EditorLayoutWidget::ApplyPreferences(const EditorPreferences& preferences) {
        ImGui::GetStyle().FontScaleMain = preferences.fontScale;
        // Put in force by ApplyLayout: at once at start, else before the next ImGui::NewFrame
        _wantedLayout = ResolveEditorLayout(preferences.layout == EditorLayoutChoice::Auto ? _autoLayout : preferences.layout);
    }

    void EditorLayoutWidget::ApplyLayout() {
        const bool chat = _wantedLayout == EditorLayoutKind::Chat;
        if (!chat) {
            // Before the workspaces show the desktop layout again, so it gets the open flags it was left with
            RestoreChatViewPanels();
        }
        SetActiveEditorLayout(_wantedLayout);
        _layoutSource.Set(_wantedLayout);
        ApplySizeProfile();
        _workspaces->SetPaged(IsPagedLayout(_wantedLayout));
        // Update opens them: at the start the panels made after this widget are not registered yet
        _chatPanelsPending = chat;
    }

    void EditorLayoutWidget::ApplySizeProfile() {
        const EditorLayoutKind layout = GetActiveEditorLayout();
        const bool touch = layout == EditorLayoutKind::Phone || (layout == EditorLayoutKind::Chat && ChatViewUsesTouchSizes(ImGui::GetIO().DisplaySize));
        // ImGuiWidget puts the profile in force before its NewFrame, the next one after this
        SetActiveImGuiSizeProfile(touch ? ImGuiSizeProfile::Touch : ImGuiSizeProfile::Pointer);
    }

    void EditorLayoutWidget::OpenChatViewPanels() {
        const Span<const PoolString> panels = GetChatViewPanels();
        for (size_t at = 0; at < panels.size(); ++at) {
            if (IEditorPanel* const panel = EditorPanelRegistry::GetInstance().Find(panels[at])) {
                _openBeforeChat[at] = panel->IsOpen();
                panel->SetOpen(true);
            }
        }
    }

    void EditorLayoutWidget::RestoreChatViewPanels() {
        const Span<const PoolString> panels = GetChatViewPanels();
        for (size_t at = 0; at < panels.size(); ++at) {
            if (_openBeforeChat[at]) {
                if (IEditorPanel* const panel = EditorPanelRegistry::GetInstance().Find(panels[at])) {
                    panel->SetOpen(*_openBeforeChat[at]);
                }
                _openBeforeChat[at].reset();
            }
        }
    }

    void EditorLayoutWidget::OnCommand(const EditorCommandEvent& event) {
        using namespace EditorCommandIds;
        if (event.commandId == kFileQuit) {
            ApplicationEvents::QuitEvent::Emit();
        } else if (event.commandId == kModeToggle) {
            CoreManager::GetWidgetManager().RequestToggle();
        } else if (event.commandId == kViewResetLayout) {
            _workspaces->Reset();
        } else if (const Optional<EditorLayoutChoice> choice = LayoutChoiceOfCommand(event.commandId)) {
            ChooseLayout(*choice);
        } else if (event.commandId == kViewOpenEditor) {
            if (GetActiveEditorLayout() == EditorLayoutKind::Chat) {
                ChooseLayout(IsChatViewStacked(ImGui::GetIO().DisplaySize) ? EditorLayoutChoice::Phone : EditorLayoutChoice::Desktop);
            }
        } else if (const Optional<EditorWorkspace> workspace = WorkspaceOfCommand(event.commandId)) {
            _workspaces->SwitchTo(*workspace);
        } else if (event.commandId == kViewCommandPalette) {
            _palette.Open();
        } else if (event.commandId == kEditLayerExport) {
            if (IsEditorCommandAvailable(PoolString(kEditLayerExport).ToStringView())) {
                ExportEditLayerWithToast();
            }
        } else if (event.commandId == kEditLayerDiscard) {
            _discardOpenPending = IsEditorCommandAvailable(PoolString(kEditLayerDiscard).ToStringView());
        } else {
            RunEditorPlayCommand(event.commandId, event.argument);
        }
    }

    void EditorLayoutWidget::ChooseLayout(EditorLayoutChoice choice) {
        EditorPreferences preferences = _settings->GetPreferences();
        preferences.layout = choice;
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

    void EditorLayoutWidget::OnImGuiNewFrame() {
        // Between frames, so the workspaces store the screen of the layout that ends and show the one that begins before any window is drawn in it
        if (_wantedLayout != GetActiveEditorLayout()) {
            ApplyLayout();
        } else if (_wantedLayout == EditorLayoutKind::Chat) {
            ApplySizeProfile();  // the display may have changed its shape
        }
        _workspaces->ApplyPending();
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
        // The control API and the manual clock change the game too
        _playModel = ReadEditorPlayModel();
        // Before the panels that draw them, which come after this widget
        TouchHighlights::GetInstance().Update(ImGui::GetIO().DeltaTime);
        if (_chatPanelsPending) {
            _chatPanelsPending = false;
            OpenChatViewPanels();
        }
        // Before the panels, which read the current page when they draw their windows
        SyncPhonePages();
        const bool paged = IsPagedLayout(GetActiveEditorLayout());

        // Cover the entire OS window work-area with a borderless, decoration-less host.
        ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(mainViewport->WorkPos);
        ImGui::SetNextWindowSize(mainViewport->WorkSize);
        ImGui::SetNextWindowViewport(mainViewport->ID);

        // A paged layout has no menu bar and no dock space: its windows lie over the host
        ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                     ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground;
        if (!paged) {
            hostFlags |= ImGuiWindowFlags_MenuBar;
        }

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::Begin("##EditorRoot", nullptr, hostFlags);
        ImGui::PopStyleVar(3);

        if (paged) {
            DrawPagedBar();
            CloseItemGap();
        } else {
            DrawMenuBar();
            MainToolbar::Draw();
            CloseItemGap();
        }
        DispatchEditorHotkeys(_settings->GetHotkeys());
        GameEditorTools* const gameTools = ActiveGameTools();
        _gameCommands.Sync(gameTools);
        _gameRunner.SetTools(gameTools);
        if (const PoolString chosen = _palette.Draw(_settings->GetHotkeys(), _gameCommands.GetCommands(), _gameCommands.GetVersion()); !chosen.Empty()) {
            EditorCommandEvent::Emit(chosen);
        }
        _gameRunner.Draw();
        DrawReloadNotice();
        DrawDiscardEditsModal();

        if (!paged) {
            // It takes what the status bar leaves; the bars are children of the host, so no dock node can overlap them
            const float dockHeight = eastl::max(0.0f, ImGui::GetContentRegionAvail().y - StatusBar::GetHeight());
            const ImGuiID dockspaceId = ImGui::GetID("MainDockSpace");

            _workspaces->Update(dockspaceId, ImVec2(mainViewport->WorkSize.x, dockHeight));

            ImGui::DockSpace(dockspaceId, ImVec2(0.0f, dockHeight), ImGuiDockNodeFlags_None);
            CloseItemGap();
            _statusBar.Draw();
        }

        ImGui::End();
        // After the host, so their windows dock into its space
        _gamePanels.Draw(gameTools);
        _toasts.Draw(paged ? 0.0f : StatusBar::GetHeight());

        // The panels' Initialize ran before the first Update, so they hear the stored preferences now
        bool preferencesChanged = !_preferencesAnnounced;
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

    Optional<EditorWorkspace> EditorLayoutWidget::GetActiveWorkspace() const {
        return _workspaces ? Optional<EditorWorkspace>(_workspaces->GetActive()) : std::nullopt;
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

    void EditorLayoutWidget::DrawReloadNotice() {
        if (_reloadNoticeLabel.empty()) {
            return;  // the notice is due once per page load, and only in a browser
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
            // The page empties the layer, writes that to IndexedDB and reloads; a failure is the only way back to this window
            switch (ReadEditLayerDiscardState()) {
                case EditLayerDiscardState::Failed:
                    _discardRunning = false;
                    _discardError = ReadEditLayerDiscardError();
                    SetPageLeaveAllowed(false);  // the page stays, so what is unsaved is asked about again
                    break;
                case EditLayerDiscardState::Idle:
                    _discardRunning = false;
                    ImGui::CloseCurrentPopup();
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
            ImGui::TextUnformatted(kDiscardEditsText);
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
            if (ImGui::Button(_discardError.empty() ? "Cancel" : "Close")) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    void EditorLayoutWidget::DrawPagedBar() {
        const bool chat = GetActiveEditorLayout() == EditorLayoutKind::Chat;
        // The height the windows start under (SyncPhonePages). A bar wider than the screen is moved sideways by a finger's drag (ImGuiTouchInput) and draws no scrollbar
        constexpr ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, GetImGuiPalette().panelBg);
        const bool visible = ImGui::BeginChild(chat ? "##ChatBar" : "##PhoneBar", ImVec2(0.0f, MainToolbar::GetHeight()), ImGuiChildFlags_AlwaysUseWindowPadding, barFlags);
        ImGui::PopStyleColor();
        if (visible) {
            PanelBarsRegistry::Draw(chat ? "ChatBarPanel" : "PhoneBarPanel");
        }
        ImGui::EndChild();
    }

    void EditorLayoutWidget::DrawMenuBar() {
        if (!ImGui::BeginMenuBar()) {
            return;
        }
        PanelBarsRegistry::Draw(kMainMenuAsset);
        ImGui::EndMenuBar();
    }

    void EditorLayoutWidget::AnnouncePreferences() const {
        const EditorPreferences& preferences = _settings->GetPreferences();
        EditorPreferencesChangedEvent::Emit(preferences.viewportGrid, preferences.viewportGridStep, preferences.viewportPreview, preferences.viewportInputMode, preferences.externalEditor,
                                            preferences.consoleHistory);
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
        // a layout saved before a window was renamed would float the window
        _workspaces->LoadLayout(MigrateLegacyWindowNames(*text));
    }

    std::expected<void, String> EditorLayoutWidget::SaveCurrentLayoutAs(StringView name) {
        StringView layout;
        if (IsPagedLayout(GetActiveEditorLayout())) {
            // The tree on screen is the merge of the windows of a paged layout, which is nobody's layout
            layout = _workspaces->GetStoredLayout();
            if (layout.empty()) {
                return std::unexpected(String(GetActiveEditorLayout() == EditorLayoutKind::Chat ? kNoChatLayoutToSave : kNoPhoneLayoutToSave));
            }
        } else {
            size_t size = 0;
            const char* text = ImGui::SaveIniSettingsToMemory(&size);
            // SaveIniSettingsToMemory cancels the pending write of imgui.ini
            ImGui::MarkIniSettingsDirty();
            layout = StringView(text, size);
        }
        const auto result = _layouts->Save(name, layout);
        if (!result) {
            LOG_ERROR("Editor: cannot save layout '{}': {}", name, result.error().detail);
            return std::unexpected(result.error().detail);
        }
        LOG_INFO("Editor: layout '{}' saved", name);
        return {};
    }

}  // namespace BECore
