#include "AssetPanelWidget.h"

#include <Apps/AppEditorTools.h>
#include <Apps/AppManager.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Generated/AssetPanelWidget.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelDrawSupport.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// The banner lists this many issues and then says how many more there are
        constexpr size_t kBannerIssues = 3;
        constexpr const char* kBannerId = "banner";

        /// The host of a `Dialogs` asset: a window that draws nothing and takes nothing, so only the modals opened from it show. It must stay a window (a popup is opened from one)
        /// and be bound to the main viewport: with viewports on, positions are desktop coordinates, and a window outside the main one gets a platform window of its own, drawn black,
        /// where its modals then open too. ImGui clamps the size up to `style.WindowMinSize`, which does not matter for such a window
        constexpr ImGuiWindowFlags kDialogsHostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                                       ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs |
                                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
        constexpr ImVec2 kDialogsHostSize{1.0f, 1.0f};

        /// The flags of the window of an asset that is no `Dialogs` host and no `Bar`; null (nothing read yet) is a docked one. A panel of the catalogue
        /// (@p listed) stands where the person or a workspace puts it, so its asset's kind keeps it out of no dock node
        ImGuiWindowFlags PanelWindowFlags(const PanelAsset* asset, bool listed) {
            return !listed && asset != nullptr && asset->window == PanelWindowKind::Floating ? ImGuiWindowFlags_NoDocking : ImGuiWindowFlags_None;
        }

        /// A broken first load has no kind and is drawn like a floating window, so its banner shows in the Phone layout whatever the current page is
        PhoneWindowRole PhoneRoleOf(const PanelAsset* asset) {
            return asset == nullptr || asset->window == PanelWindowKind::Floating ? PhoneWindowRole::Floating : PhoneWindowRole::Page;
        }

    }  // namespace

    AssetPanelWidget::~AssetPanelWidget() {
        _controlHandle.Reset();
        _catalogHandle.Reset();
        _panelHandle.Reset();
        _barHandle.Reset();
        EndBarFrame();
        // The members are destroyed after this body, so the models can still be told
        _open = false;
        NotifyOpenChanged();
    }

    bool AssetPanelWidget::Initialize(IDeserializer& /*deserializer*/) {
        Connect();
        return true;
    }

    void AssetPanelWidget::Connect() {
        Subscribe<EditorCommandEvent, &AssetPanelWidget::OnCommand>(this);
        Subscribe<ConfigEvents::ConfigChangedEvent, &AssetPanelWidget::OnConfigChanged>(this);
        Subscribe<ConfigEvents::ConfigReloadFailedEvent, &AssetPanelWidget::OnReloadFailed>(this);
        _sources.SetParent(&PanelDataSources::GetInstance());
        LoadAsset();
    }

    void AssetPanelWidget::SetHosted(MoveOnlyFunction<void()> onFocus) {
        _onHostedFocus = std::move(onFocus);
    }

    void AssetPanelWidget::SetConfigManager(const ConfigManager& configs) {
        _configs = &configs;
    }

    void AssetPanelWidget::SetAsset(StringView name) {
        _asset = String(name);
    }

    const ConfigManager& AssetPanelWidget::Configs() const {
        return _configs != nullptr ? *_configs : CoreManager::GetConfigManager();
    }

    const AppEditorTools* AssetPanelWidget::AppTools() const {
        return AppManager::IsInstanceCreated() ? &AppManager::GetInstance().GetEditorTools() : nullptr;
    }

    uint64_t AssetPanelWidget::RegistryVersion() const {
        const AppEditorTools* tools = AppTools();
        return tools != nullptr ? tools->GetVersion() : 0;
    }

    bool AssetPanelWidget::IsKnownCommand(StringView name) {
        if (FindEditorCommand(name) != nullptr) {
            return true;
        }
        // The kinds may not be known yet, when this widget is listed before the Documents dialog
        AppDocuments& documents = AppDocuments::GetInstance();
        documents.Discover();
        if (documents.FindCommand(name) != nullptr) {
            return true;
        }
        _namesAppCommand = true;
        const AppEditorTools* tools = AppTools();
        return tools != nullptr && tools->FindCommand(name);
    }

    void AssetPanelWidget::LoadAsset() {
        _namesAppCommand = false;
        _seenRegistryVersion = RegistryVersion();
        const auto isKnownCommand = [this](StringView name) { return IsKnownCommand(name); };
        const FunctionRef<bool(StringView)> knownCommand(isKnownCommand);
        const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
        const FunctionRef<bool(StringView)> knownCategory(IsKnownPanelCategory);
        PanelValidationContext context;
        context.isKnownCommand = knownCommand;
        context.isKnownModel = knownModel;
        context.isKnownCategory = knownCategory;
        _holder.Load(Configs(), _asset, context);
        OnAssetChanged();
    }

    void AssetPanelWidget::OnAssetChanged() {
        const PanelAsset* asset = _holder.Current().Get();
        if (asset == nullptr) {
            // A first load that failed: the banner is the only content, and it is shown at once, since nothing else tells that the file is wrong
            if (!_openDecided) {
                _open = true;
                _openDecided = true;
                _fade.Snap(_open);
            }
            _windowTitle = Format("{}###{}", _asset, _asset);
            _pageId = PoolString::Intern(StringView(_asset));
            _hasTitleBinding = false;
            return;
        }
        _offered = asset->command.empty() || IsEditorCommandAvailable(asset->command);
        if (!_offered) {
            _open = false;
            NotifyOpenChanged();
            _barHandle.Reset();
            _panelHandle.Reset();
            _catalogHandle.Reset();
            _controlHandle.Reset();
            _models.clear();
            return;
        }
        if (!_openDecided) {
            _open = asset->open;
            _openDecided = true;
            // Open from the start is no opening, also after a mode switch
            _fade.Snap(_open);
        }
        if (_holder.Version() == _preparedVersion) {
            return;
        }
        _preparedVersion = _holder.Version();
        _windowTitle = Format("{}###{}", asset->title, asset->id);
        _pageId = PoolString::Intern(StringView(asset->id));
        _titleText = asset->title;
        _hasTitleBinding = false;
        if (!asset->titleBind.empty()) {
            // The loader refused a bad `titleBind`, so a parse failure here leaves the plain title
            if (std::expected<PanelBinding, String> binding = ParseBinding(asset->titleBind)) {
                _titleBinding = std::move(*binding);
                _hasTitleBinding = true;
            }
        }
        _interpreter.Prepare(_holder.Current());
        SyncModels();
        SyncPanelRegistration(*asset);
        SyncCatalogRegistration(*asset);
        SyncControlRegistration(*asset);
    }

    void AssetPanelWidget::SyncCatalogRegistration(const PanelAsset& asset) {
        if (Optional<PanelCatalogEntry> entry = MakePanelCatalogEntry(asset, *this, static_cast<bool>(_onHostedFocus))) {
            entry->asset = _asset;
            _catalogHandle = PanelCatalog::GetInstance().Register(std::move(*entry));
        } else {
            _catalogHandle.Reset();
        }
    }

    void AssetPanelWidget::SyncControlRegistration(const PanelAsset& asset) {
        _windowKind = asset.window;
        _openCommand = asset.command;
        _commands = CollectPanelCommands(asset);
        if (!_controlHandle) {
            _controlHandle = PanelControlRegistry::GetInstance().Register(*this);
        }
    }

    void AssetPanelWidget::SyncPanelRegistration(const PanelAsset& asset) {
        if (asset.window != PanelWindowKind::Docked) {
            _panelHandle.Reset();
        } else if (!_panelHandle || _panelId != asset.id) {
            _panelId = asset.id;
            _panelHandle = EditorPanelRegistry::GetInstance().Register(PoolString::Intern(StringView(_panelId)), *this);
        }
    }

    void AssetPanelWidget::SetOpen(bool open) {
        _open = open;
        _fade.Snap(open);
    }

    void AssetPanelWidget::SyncModels() {
        Vector<ModelEntry> next;
        for (const PanelSource& source : _holder.Current()->sources) {
            if (source.model.empty()) {
                continue;
            }
            ModelEntry entry;
            for (ModelEntry& old : _models) {
                if (old.model != nullptr && old.name == source.name && old.modelName == source.model) {
                    entry = std::move(old);
                    break;
                }
            }
            if (entry.model == nullptr) {
                entry.name = source.name;
                entry.modelName = source.model;
                entry.model = CreatePanelModel(source.model);
                if (entry.model == nullptr) {
                    continue;
                }
                IPanelModel* model = entry.model.Get();
                model->Initialize();
                entry.handle = _sources.Register(source.name, [model] { return model->GetObject(); });
                if (_notifiedOpen) {
                    model->OnOpenChanged(true);
                }
            }
            next.push_back(std::move(entry));
        }
        // What is left in the old list was dropped by this asset
        if (_notifiedOpen) {
            for (const ModelEntry& dropped : _models) {
                if (dropped.model != nullptr) {
                    dropped.model->OnOpenChanged(false);
                }
            }
        }
        _models = std::move(next);
    }

    void AssetPanelWidget::NotifyOpenChanged() {
        if (_open == _notifiedOpen) {
            return;
        }
        _notifiedOpen = _open;
        for (const ModelEntry& entry : _models) {
            entry.model->OnOpenChanged(_open);
        }
    }

    void AssetPanelWidget::NotifyFocus() {
        if (_focusArrival.Update()) {
            for (const ModelEntry& entry : _models) {
                entry.model->OnFocusGained();
            }
            if (_onHostedFocus) {
                _onHostedFocus();
            }
        }
    }

    void AssetPanelWidget::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        if (event.name.ToStringView() == StringView(_asset)) {
            _reloadPending = true;
            // A change after a failure is the newer news: the load decides what the banner says
            _failurePending = false;
        }
    }

    void AssetPanelWidget::ApplyPendingReload() {
        if (_reloadPending) {
            _reloadPending = false;
            LoadAsset();
            // A failure told after the change and before this load: the load would have cleared it
            if (_failurePending) {
                _failurePending = false;
                _holder.ApplyReloadFailure(_pendingFailure);
            }
        }
    }

    void AssetPanelWidget::OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event) {
        if (event.name.ToStringView() == StringView(_asset)) {
            if (_reloadPending) {
                _pendingFailure = event.reason;
                _failurePending = true;
            } else {
                _holder.ApplyReloadFailure(event.reason);
            }
        }
    }

    void AssetPanelWidget::OnCommand(const EditorCommandEvent& event) {
        if (!_offered) {
            return;
        }
        const PanelAsset* asset = _holder.Current().Get();
        const StringView id = event.commandId.ToStringView();
        // A `Dialogs` host and a `Bar` are always open: their command, when they have one, reaches the models like any other
        const bool alwaysOpen = asset != nullptr && (asset->window == PanelWindowKind::Dialogs || asset->window == PanelWindowKind::Bar);
        if (asset != nullptr && !alwaysOpen && !asset->command.empty() && id == StringView(asset->command)) {
            if (!_open && RefusePanelInLayout(_pageId, asset->title)) {
                return;
            }
            IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
            if (_open && host != nullptr && host->BringCoveredPanelToFront(_pageId)) {
                return;
            }
            _open = !_open;
            return;
        }
        if (!_open) {
            return;
        }
        RunModelCommand(id, event.argument);
        ApplyPendingReload();
    }

    bool AssetPanelWidget::RunModelCommand(StringView id, StringView argument) const {
        for (const ModelEntry& entry : _models) {
            if (entry.model->RunCommand(id, argument)) {
                return true;
            }
        }
        return false;
    }

    void AssetPanelWidget::Draw() {}

    void AssetPanelWidget::Update() {
        // A bar nobody drew last frame still owes its models the end of that frame
        EndBarFrame();
        // A game starting, switching or stopping decides again which of the asset's command names exist
        if (_namesAppCommand && RegistryVersion() != _seenRegistryVersion) {
            _reloadPending = true;
        }
        ApplyPendingReload();
        if (!_offered) {
            return;
        }
        const PanelAsset* asset = _holder.Current().Get();
        const bool dialogs = asset != nullptr && asset->window == PanelWindowKind::Dialogs;
        const bool bar = asset != nullptr && asset->window == PanelWindowKind::Bar;
        SyncBarRegistration(bar);
        if (dialogs || bar) {
            _open = true;
        }
        NotifyOpenChanged();
        if (!_open) {
            _focusArrival.Reset();
            DrawFadingOut();
            return;
        }
        for (const ModelEntry& entry : _models) {
            entry.model->Update();
        }
        if (bar) {
            // The caller's window draws it, between this `Update` and the end of the frame
            _barFrameOpen = true;
            return;
        }
        SyncTitle();
        ImGuiWindowFlags flags = ImGuiWindowFlags_None;
        if (dialogs) {
            flags = kDialogsHostFlags;
            const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(mainViewport->Pos);
            ImGui::SetNextWindowViewport(mainViewport->ID);
            ImGui::SetNextWindowSize(kDialogsHostSize);
        } else {
            flags = PanelWindowFlags(asset, static_cast<bool>(_catalogHandle));
            _fade.Advance(true, ImGui::GetIO().DeltaTime, kPanelFadeSeconds);
        }
        _result.Clear();
        // The Phone layout draws one page at a time; the window of another stays open and its models go on, like those of a closed dock tab
        if (!dialogs && !BeginPhonePage(_pageId, PhoneRoleOf(asset), flags)) {
            // No window has the focus now, so the next one it has is a new arrival
            _focusArrival.Reset();
        } else {
            if (!dialogs && asset != nullptr && (asset->width > 0.0f || asset->height > 0.0f)) {
                SetNextDesktopWindowSize(ImVec2(asset->width, asset->height));
            }
            if (!dialogs && asset != nullptr && (asset->window == PanelWindowKind::Floating || asset->place == PanelPlace::Window) && !IsPagedLayout(GetActiveEditorLayout())) {
                SetNextPanelWindowPos(_windowTitle.c_str(), ImVec2(asset->width, asset->height));
            }
            // A dialog is not faded: its host draws nothing, and the alpha would reach its modals
            const ScopedAlpha alpha(dialogs ? 1.0f : _fade.Alpha());
            // No close button on a host that is always open
            const bool shown = ImGui::Begin(_windowTitle.c_str(), dialogs ? nullptr : &_open, flags);
            // Asked of a collapsed window too, which can have the focus
            NotifyFocus();
            if (shown) {
                DrawBanner();
                if (_interpreter.IsPrepared()) {
                    _interpreter.SetChordText(PanelChordTextRegistry::GetInstance().Get());
                    _interpreter.Draw(_sources, _result);
                }
                const ImVec2 content = ImGui::GetCurrentWindow()->ContentSize;
                _contentWidth = content.x;
                _contentHeight = content.y;
            }
            // Outside `shown`: a collapsed window keeps its title bar
            if (IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get()) {
                host->DrawPanelHeader(_pageId);
            }
            ImGui::End();
        }
        // The close button wrote `_open` inside `Begin`
        NotifyOpenChanged();
        for (const ModelEntry& entry : _models) {
            entry.model->EndUpdate();
        }
        EmitClick();
    }

    void AssetPanelWidget::DrawFadingOut() {
        if (_fade.IsHidden()) {
            return;
        }
        _fade.Advance(false, ImGui::GetIO().DeltaTime, kPanelFadeSeconds);
        if (_fade.IsHidden()) {
            return;
        }
        const PanelAsset* const asset = _holder.Current().Get();
        ImGuiWindowFlags flags = PanelWindowFlags(asset, static_cast<bool>(_catalogHandle)) | ImGuiWindowFlags_NoInputs;
        // In the Phone layout a window that is not the page is not faded either
        if (!BeginPhonePage(_pageId, PhoneRoleOf(asset), flags)) {
            return;
        }
        const ScopedAlpha alpha(_fade.Alpha());
        // Only keeps the close button drawn: the window takes no input, so nothing clears it
        bool shown = true;
        if (ImGui::Begin(_windowTitle.c_str(), &shown, flags)) {
            // The models are not updated any more, so nothing of theirs is read. The room stays, or the scroll of the window would be lost
            ImGui::Dummy(ImVec2(_contentWidth, _contentHeight));
        }
        ImGui::End();
    }

    void AssetPanelWidget::EmitClick() {
        if (_result.clicked) {
            // The walk is over: a command may change the list it walked, or the asset itself
            const StringView name(_result.command);
            if (const EditorCommand* command = FindEditorCommand(name)) {
                EditorCommandEvent::Emit(command->id, _result.argument);
            } else if (const AppDocumentCommandEntry* const documentCommand = AppDocuments::FindExistingCommand(name)) {
                EditorCommandEvent::Emit(documentCommand->id, _result.argument);
            } else if (const AppEditorTools* tools = AppTools()) {
                // `AppCommandRunner` answers a game's method id; the name came from the registry, not from the file's text
                if (const IntrusivePtr<AppToolCommandEntry> entry = tools->FindCommand(name)) {
                    EditorCommandEvent::Emit(PoolString::Intern(StringView(entry->method)), _result.argument);
                }
            }
        }
    }

    void AssetPanelWidget::SyncBarRegistration(bool bar) {
        if (!bar) {
            _barHandle.Reset();
        } else if (!_barHandle) {
            _barHandle = PanelBarsRegistry::GetInstance().Register(_asset, *this);
        }
    }

    void AssetPanelWidget::EndBarFrame() {
        if (_barFrameOpen) {
            _barFrameOpen = false;
            for (const ModelEntry& entry : _models) {
                entry.model->EndUpdate();
            }
        }
    }

    void AssetPanelWidget::DrawBar() {
        if (!_interpreter.IsPrepared()) {
            return;
        }
        DrawBarBanner();
        _result.Clear();
        _interpreter.SetChordText(PanelChordTextRegistry::GetInstance().Get());
        _interpreter.Draw(_sources, _result);
        EndBarFrame();
        EmitClick();
    }

    void AssetPanelWidget::SyncTitle() {
        if (!_hasTitleBinding) {
            return;
        }
        const PanelAsset* asset = _holder.Current().Get();
        if (asset == nullptr) {
            return;
        }
        StringView text;
        if (_titleReader.ReadText(_sources, _titleBinding, _titleScratch, text) != PanelReadStatus::Ok) {
            text = StringView(asset->title);
        }
        if (text != StringView(_titleText)) {
            _titleText = String(text);
            _windowTitle = Format("{}###{}", _titleText, asset->id);
        }
    }

    void AssetPanelWidget::DrawBarBanner() const {
        const Vector<PanelIssue>& issues = _holder.Issues();
        const String& failure = _holder.Failure();
        if (issues.empty() && failure.empty()) {
            return;
        }
        // A bar has no room for a list: the first problem, on the line the bar would start at
        ImGui::PushID(kBannerId);
        if (!failure.empty()) {
            ImGui::TextColored(GetImGuiPalette().error, "Could not reload: %s", failure.c_str());
        } else {
            ImGui::TextColored(GetImGuiPalette().error, "%s: %s", issues[0].where.c_str(), issues[0].message.c_str());
        }
        ImGui::PopID();
    }

    void AssetPanelWidget::DrawBanner() const {
        const Vector<PanelIssue>& issues = _holder.Issues();
        const String& failure = _holder.Failure();
        if (issues.empty() && failure.empty()) {
            return;
        }
        ImGui::PushID(kBannerId);
        ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().error);
        if (!failure.empty()) {
            ImGui::TextWrapped("Could not reload: %s", failure.c_str());
        }
        const size_t shown = std::min(issues.size(), kBannerIssues);
        for (size_t i = 0; i < shown; ++i) {
            ImGui::TextWrapped("%s: %s", issues[i].where.c_str(), issues[i].message.c_str());
        }
        if (issues.size() > shown) {
            ImGui::Text("and %zu more", issues.size() - shown);
        }
        ImGui::PopStyleColor();
        ImGui::PopID();
        ImGui::Separator();
    }

}  // namespace BECore
