#include "ConfigAssetInspector.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/AssetInspectorWindow.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteDetail.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kNoPanel = "Read only: this editor has no ConfigEditorPanel widget, which keeps the edits of the configs";
        constexpr StringView kSpritesUnderTheFile = "Read only: the sprites are edited under the file in Files";
        constexpr StringView kNoSpritesWidget = "Read only: this editor has no SpriteLibraryPanel widget, which edits the sprites";
        constexpr StringView kNotLoaded = "Read only: this file is not the loaded config of its name (another file of that name wins, or it was made after the start)";

    }  // namespace

    ConfigAssetInspector::ConfigAssetInspector(const AssetInspectorContext& context, ConfigAssetRole role)
        : _host(context.host), _path(context.path), _role(role), _detail(context.detail), _reloadPopup(Format("Unsaved Changes###ConfigAssetReload/{}", context.path.ToStringView())) {
        // Marked at once, so the window has its session before it is drawn
        if (ConfigDocumentStore* const store = role == ConfigAssetRole::Main ? FindStore() : nullptr) {
            store->Show(_config, this);
        }
    }

    ConfigAssetInspector::~ConfigAssetInspector() {
        Release();
    }

    void ConfigAssetInspector::Release() {
        GiveBackUndoTarget();
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get(); store != nullptr && !_config.Empty()) {
            store->Unshow(_config, this);
        }
    }

    bool ConfigAssetInspector::RefusesLibrary() const {
        FindStore();
        return _library;
    }

    ConfigDocumentStore* ConfigAssetInspector::FindStore() const {
        ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get();
        if (store == nullptr) {
            _config = PoolString{};
            _library = false;
            _refusal = kNoPanel;
            _epoch = 0;
            return nullptr;
        }
        const ConfigManager& manager = store->GetConfigManager();
        if (_epoch != store->GetEpoch() || _configCount != manager.GetConfigCount()) {
            _epoch = store->GetEpoch();
            _configCount = manager.GetConfigCount();
            FindConfig(manager);
        }
        return _config.Empty() ? nullptr : store;
    }

    void ConfigAssetInspector::FindConfig(const ConfigManager& manager) const {
        _config = PoolString{};
        _library = false;
        _refusal = kNotLoaded;
        const PoolString name = FindConfigOfFile(manager, _path.ToStringView());
        if (name.Empty()) {
            return;
        }
        if (name == ConfigNames::textureLibrary && _role == ConfigAssetRole::Main) {
            _library = true;
            _refusal = _detail ? kNoSpritesWidget : kSpritesUnderTheFile;
            // A cooked config has no document: its session shows that it is read-only
        } else if (manager.GetConfig(name) || manager.IsBinaryConfig(name)) {
            _config = name;
            _refusal = {};
        }
    }

    ConfigDocumentSession* ConfigAssetInspector::FindSession() const {
        const ConfigDocumentStore* const store = FindStore();
        return store != nullptr ? store->Find(_config) : nullptr;
    }

    StringView ConfigAssetInspector::GetRefusal() const {
        FindStore();
        return _refusal;
    }

    bool ConfigAssetInspector::HasUnsavedEdits() const {
        const ConfigDocumentSession* const session = FindSession();
        return session != nullptr && session->HasUnsavedEdits();
    }

    void ConfigAssetInspector::OnFocusGained() {
        // A window that takes no edit leaves the target, as every other window does
        if (ConfigDocumentStore* const store = FindStore()) {
            store->ClaimSave(*this);
            EditorUndoRegistry::GetInstance().Focus(*this);
        } else if (_detail && RefusesLibrary()) {
            FocusSpriteDetail();
        }
    }

    void ConfigAssetInspector::OnHidden() {
        GiveBackUndoTarget();
        if (_detail && RefusesLibrary()) {
            HideSpriteDetail();
        }
    }

    void ConfigAssetInspector::GiveBackUndoTarget() {
        EditorUndoRegistry::GetInstance().Release(*this);
        if (ConfigDocumentStore* const store = ConfigDocumentStoreRegistry::GetInstance().Get()) {
            store->ReleaseSave(*this);
        }
    }

    bool ConfigAssetInspector::RunCommand(StringView id) {
        if (!EditorUndoRegistry::GetInstance().IsTarget(*this)) {
            return false;
        }
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        ConfigDocumentSession* const session = FindSession();
        // The views see a step by the version of the history
        const auto textChanged = [](StringView) {};
        if (is(EditorCommandIds::kEditUndo)) {
            if (session != nullptr) {
                session->Undo(textChanged);
            }
        } else if (is(EditorCommandIds::kEditRedo)) {
            if (session != nullptr) {
                session->Redo(textChanged);
            }
        } else if (is(EditorCommandIds::kConfigSave)) {
            Save();
        } else if (is(EditorCommandIds::kConfigEditorSaveOverDisk)) {
            SaveOverDisk();
        } else {
            return false;
        }
        return true;
    }

    bool ConfigAssetInspector::TakeFileWritten() {
        return eastl::exchange(_written, false);
    }

    const CommandHistory& ConfigAssetInspector::GetHistory() const {
        const ConfigDocumentSession* const session = FindSession();
        return session != nullptr ? session->GetHistory() : _noHistory;
    }

    EditResult ConfigAssetInspector::JumpTo(size_t position) {
        ConfigDocumentSession* const session = FindSession();
        return session != nullptr ? session->JumpTo(position, [](StringView) {}) : EditResult::NothingToDo;
    }

    void ConfigAssetInspector::Save() {
        // The rule of the Save button: only edits are written
        ConfigDocumentSession* const session = FindSession();
        if (session == nullptr || !session->HasUnsavedEdits()) {
            return;
        }
        // A window that already says the file is gone needs no second Save to write it anew
        const AssetInspectorWindow* const window = _detail ? nullptr : _host.Find(_path.ToStringView());
        const bool anew = window != nullptr && window->missing && FindStore()->GetConfigManager().GetConfigDiskState(_config) == ConfigDiskState::Gone;
        _written = (anew ? session->SaveOverDisk() : session->Save()) || _written;
    }

    void ConfigAssetInspector::SaveOverDisk() {
        if (ConfigDocumentSession* const session = FindSession(); session != nullptr && session->OffersSaveOverDisk()) {
            _written = session->SaveOverDisk() || _written;
        }
    }

    void ConfigAssetInspector::Reload() {
        if (ConfigDocumentSession* const session = FindSession(); session != nullptr && session->Reload()) {
            _written = true;
        }
    }

    void ConfigAssetInspector::DrawActions(const ConfigDocumentSession& session, bool& save, bool& saveOver, bool& reload) const {
        const bool unsaved = session.HasUnsavedEdits();
        ImGui::BeginDisabled(!unsaved);
        save = IconTextButton(ICON_LC_SAVE, "Save", "Write the unsaved changes to the config file");
        ImGui::EndDisabled();
        ImGui::SameLine();
        reload = IconTextButton(ICON_LC_REFRESH_CW, "Reload", "Read the config again from disk");
        if (session.OffersSaveOverDisk()) {
            ImGui::SameLine();
            saveOver = IconTextButton(ICON_LC_SAVE, "Save over", "Write the unsaved changes over the file that changed on disk");
        }
        if (unsaved) {
            ImGui::SameLine();
            ImGui::TextColored(GetImGuiPalette().warning, "(unsaved changes)");
        }
        if (session.ShowsChangedOnDiskNotice()) {
            DrawAssetWarning("changed on disk, unsaved edits dropped");
        }
        if (session.ShowsReloadFailedNotice()) {
            DrawAssetWarning("the file changed on disk and cannot be read; a save is refused");
        }
        if (!session.GetTextModeNote().empty()) {
            DrawAssetLine(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), session.GetTextModeNote());
        }
        ImGui::Separator();
    }

    void ConfigAssetInspector::DrawReloadQuestion(const ConfigDocumentSession& session, bool& discard) const {
        ConstrainNextPopup();
        if (!ImGui::BeginPopupModal(_reloadPopup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        const StringView name = _config.ToStringView();
        ImGui::Text("You have unsaved changes in '%.*s'.", static_cast<int>(name.size()), name.data());
        ImGui::TextUnformatted("Reload from disk and discard all changes?");
        ImGui::Separator();
        discard = IconTextButton(ICON_LC_UNDO_2, "Discard & Reload");
        ImGui::SameLine();
        const bool cancel = IconTextButton(ICON_LC_X, "Cancel") || TakeBackDismiss() || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
        // The edits may go while the question is open, to a change on disk or another editor of the session
        if (discard || cancel || !session.HasUnsavedEdits()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void ConfigAssetInspector::Draw() {
        ConfigDocumentStore* const store = FindStore();
        if (store == nullptr) {
            _drewRefusal = true;
            GiveBackUndoTarget();
            if (!(_detail && RefusesLibrary() && DrawSpriteDetail({}))) {
                DrawAssetWarning(_refusal);
            }
            return;
        }
        // Every frame: a store that is new since the window opened has to hear of it
        ConfigDocumentSession& session = store->Show(_config, this);
        // The focus may have arrived while there was no config to claim for. A `Section` is claimed for by whoever draws it, so it takes the target
        // from no inspector above it
        if (eastl::exchange(_drewRefusal, false) && _role == ConfigAssetRole::Main && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            OnFocusGained();
        }
        if (EditorUndoRegistry::GetInstance().IsTarget(*this)) {
            store->ClaimSave(*this);
        }
        bool save = false;
        bool saveOver = false;
        bool reload = false;
        bool discard = false;
        ImGui::PushID("configAsset");
        DrawActions(session, save, saveOver, reload);
        if (reload && session.HasUnsavedEdits()) {
            ImGui::OpenPopup(_reloadPopup.c_str());
            reload = false;
        }
        DrawReloadQuestion(session, discard);
        _view.Draw(session);
        ImGui::PopID();
        // After the walk: both replace what it reads
        if (save) {
            Save();
        }
        if (saveOver) {
            SaveOverDisk();
        }
        if (reload || discard) {
            Reload();
        }
    }

}  // namespace BECore
