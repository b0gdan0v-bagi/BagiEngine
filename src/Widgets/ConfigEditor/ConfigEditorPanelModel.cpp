#include "ConfigEditorPanelModel.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/ConfigEditorPanelModel.gen.hpp>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        constexpr StringView kTreeSlotName = "configTree";

    }  // namespace

    void ConfigEditorPanelModel::Initialize() {
        _store.Initialize();
        // The documents of the content roots a game registered are configs of the list; the manager does not load them itself
        _store.GetConfigManager().LoadContentRoots();
        _storeHandle = ConfigDocumentStoreRegistry::GetInstance().Register(_store);
        _documents = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendDocuments(out); }, [this](StringView id) { SaveDocument(id); });
        _contentDocuments = CoreManager::GetContentDocuments().Add(_documentSource);
        _configFiles = AssetConfigFilesRegistry::GetInstance().Register(*this);
        // The closure keeps `this` only: it is called inside the frame and the handle ends with the model
        _treeSlot = PanelSlots::GetInstance().Register(kTreeSlotName, [this] { DrawConfig(); });
        Subscribe<AssetSelectedEvent, &ConfigEditorPanelModel::OnAssetSelected>(this);
    }

    TypedRef ConfigEditorPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ConfigEditorPanelModel::UseConfigManager(ConfigManager* manager) {
        _store.UseConfigManager(manager);
        _viewDirty = true;
    }

    void ConfigEditorPanelModel::AppendConfigFiles(Vector<PoolString>& out) const {
        AppendConfigFilePaths(_store.GetConfigManager(), out);
    }

    void ConfigEditorPanelModel::AppendDocuments(Vector<EditorDocumentState>& out) {
        const auto append = [this, &out](PoolString name, bool dirty) { out.push_back(MakeConfigDocument(_store.GetConfigManager(), EditorDocumentKind::Config, name.ToStringView(), dirty, name)); };
        const PoolString selected = _store.GetSelectedName();
        if (!selected.Empty()) {
            append(selected, HasUnsavedEdits());
        }
        // A client and the window of an asset edit configs the panel does not show
        _store.ForEachSession([selected, &append](ConfigDocumentSession& session) {
            if (session.GetName() != selected && session.HasUnsavedEdits()) {
                append(session.GetName(), true);
            }
        });
    }

    void ConfigEditorPanelModel::SaveDocument(StringView id) {
        const Optional<StringView> name = DocumentIdName(EditorDocumentKind::Config, id);
        const Optional<PoolString> config = name ? PoolString::Find(*name) : Optional<PoolString>{};
        if (ConfigDocumentSession* const session = config ? _store.Find(*config) : nullptr) {
            session->Save();
            _viewDirty = true;
        }
    }

    bool ConfigEditorPanelModel::DropStagedForChange(PoolString changedConfig) {
        _viewDirty = true;
        return _store.DropForChange(changedConfig);
    }

    void ConfigEditorPanelModel::SelectConfig(PoolString name) {
        _store.Select(name);
        _viewDirty = true;
    }

    void ConfigEditorPanelModel::ReloadSelectedConfig() {
        if (ConfigDocumentSession* const session = _store.GetSelected()) {
            session->Reload();
            _viewDirty = true;
        }
    }

    void ConfigEditorPanelModel::SaveSelectedConfig() {
        if (ConfigDocumentSession* const session = _store.GetSelected()) {
            session->Save();
            _viewDirty = true;
        }
    }

    StagedChanges& ConfigEditorPanelModel::GetStagedChanges() {
        ConfigDocumentSession* const session = _store.GetSelected();
        ASSERT(session != nullptr);
        return session->GetStagedChanges();
    }

    void ConfigEditorPanelModel::StageText(const ConfigTextAddress& address, StringView value) {
        if (ConfigDocumentSession* const session = _store.GetSelected()) {
            session->StageText(address, value);
        }
    }

    EditResult ConfigEditorPanelModel::Undo() {
        return GetHistory().CanUndo() ? JumpTo(GetHistory().GetPosition() - 1) : EditResult::NothingToDo;
    }

    EditResult ConfigEditorPanelModel::Redo() {
        return JumpTo(GetHistory().GetPosition() + 1);
    }

    EditResult ConfigEditorPanelModel::JumpTo(size_t position) {
        ConfigDocumentSession* const session = _store.GetSelected();
        if (session == nullptr) {
            return EditResult::NothingToDo;
        }
        // The view of the session sees the step by the version of the history, so nothing of its fields is forgotten here
        const EditResult result = session->JumpTo(position, [](StringView) {});
        if (result != EditResult::NothingToDo) {
            RebuildView();
        }
        return result;
    }

    void ConfigEditorPanelModel::DrawConfig() {
        if (ConfigDocumentSession* const session = _store.GetSelected()) {
            _sessionView.Draw(*session);
        }
    }

    void ConfigEditorPanelModel::SelectByName(StringView name) {
        // The name comes from a file or a control request: it is matched against the loaded configs and never interned
        for (const PoolString config : _store.GetConfigManager().GetAllConfigNames()) {
            if (config.ToStringView() != name) {
                continue;
            }
            if (config != _store.GetSelectedName()) {
                // A window that shows the config left keeps its edits, so nothing is asked
                if (!HasUnsavedEdits() || _store.IsShown(_store.GetSelectedName())) {
                    SelectConfig(config);
                } else {
                    _pendingSwitchConfig = config;
                    _showSwitchConfirm = true;
                }
            }
            break;
        }
        _viewDirty = true;
    }

    void ConfigEditorPanelModel::OnAssetSelected(const AssetSelectedEvent& event) {
        const PoolString chosen = event.kind == AssetKind::Config ? FindConfigOfFile(_store.GetConfigManager(), event.path.ToStringView()) : PoolString{};
        if (chosen == _store.GetSelectedName()) {
            return;
        }
        // A question about the config left has nothing to answer any more
        _showReloadConfirm = false;
        _showSwitchConfirm = false;
        _pendingSwitchConfig = PoolString{};
        SelectConfig(chosen);
    }

    void ConfigEditorPanelModel::RequestReload() {
        if (_store.GetSelectedName().Empty()) {
            return;
        }
        if (!HasUnsavedEdits()) {
            ReloadSelectedConfig();
        } else {
            _showReloadConfirm = true;
        }
        _viewDirty = true;
    }

    void ConfigEditorPanelModel::OnFocusGained() {
        EditorUndoRegistry::GetInstance().Focus(*this);
    }

    void ConfigEditorPanelModel::OnOpenChanged(bool open) {
        if (open) {
            // A window may have saved while the panel was not updated
            _viewDirty = true;
        } else {
            EditorUndoRegistry::GetInstance().Release(*this);
        }
    }

    bool ConfigEditorPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kEditUndo) || is(EditorCommandIds::kEditRedo)) {
            if (!EditorUndoRegistry::GetInstance().IsTarget(*this)) {
                return false;
            }
            // Both rebuild the view themselves
            if (is(EditorCommandIds::kEditUndo)) {
                Undo();
            } else {
                Redo();
            }
            return true;
        }
        if (is(EditorCommandIds::kConfigSave)) {
            // Another editor of the configs is what the person looks at, and saves its own
            if (_store.IsSaveClaimed()) {
                return false;
            }
            // The rule of the Save button: a config is selected and has unsaved edits
            if (HasUnsavedEdits()) {
                SaveSelectedConfig();
            }
        } else if (is(EditorCommandIds::kConfigEditorSelect)) {
            SelectByName(argument);
        } else if (is(EditorCommandIds::kConfigEditorReload)) {
            RequestReload();
        } else if (is(EditorCommandIds::kConfigEditorReloadDiscard)) {
            _showReloadConfirm = false;
            ReloadSelectedConfig();
        } else if (is(EditorCommandIds::kConfigEditorReloadCancel)) {
            _showReloadConfirm = false;
        } else if (is(EditorCommandIds::kConfigEditorSwitchDiscard)) {
            _showSwitchConfirm = false;
            if (!_pendingSwitchConfig.Empty()) {
                if (ConfigDocumentSession* const session = _store.GetSelected()) {
                    session->Reset();
                }
                SelectConfig(_pendingSwitchConfig);
            }
            _pendingSwitchConfig = PoolString{};
        } else if (is(EditorCommandIds::kConfigEditorSwitchCancel)) {
            _showSwitchConfirm = false;
            _pendingSwitchConfig = PoolString{};
        } else {
            return false;
        }
        _viewDirty = true;
        RebuildView();
        return true;
    }

    void ConfigEditorPanelModel::Update() {
        // The drawers edit while the slot is drawn, and the document under the selection may be replaced: both are read each frame, cheaply
        ConfigManager& configManager = _store.GetConfigManager();
        const size_t configCount = configManager.GetConfigCount();
        const PoolString selected = _store.GetSelectedName();
        const bool configPresent = !selected.Empty() && static_cast<bool>(configManager.GetConfig(selected));
        const ConfigDocumentSession* const session = _store.GetSelected();
        const uint32_t openCount = session != nullptr ? session->GetOpenCount() : 0;
        if (_viewDirty || configCount != _builtConfigCount || configPresent != _builtConfigPresent || openCount != _builtOpenCount || HasUnsavedEdits() != _view.hasStaged) {
            RebuildView();
        }
    }

    void ConfigEditorPanelModel::RebuildView() {
        ConfigManager& configManager = _store.GetConfigManager();
        const PoolString selected = _store.GetSelectedName();
        ConfigDocumentSession* const session = _store.GetSelected();
        const Vector<PoolString> names = configManager.GetAllConfigNames();
        _builtConfigCount = configManager.GetConfigCount();
        _builtConfigPresent = !selected.Empty() && static_cast<bool>(configManager.GetConfig(selected));
        _builtOpenCount = session != nullptr ? session->GetOpenCount() : 0;

        _view.configs.resize(names.size());
        for (size_t i = 0; i < names.size(); ++i) {
            _view.configs[i].name = String(names[i].ToStringView());
            _view.configs[i].selected = names[i] == selected;
        }
        _view.configsCount = Format("({})", names.size());

        const bool hasSelection = !selected.Empty();
        _view.hasSelection = hasSelection;
        _view.noSelection = !hasSelection;
        _view.configName = String(selected.ToStringView());
        _view.filePathText.clear();
        if (hasSelection) {
            const Path filePath = configManager.GetConfigFilePath(selected);
            if (!filePath.View().empty()) {
                _view.filePathText = Format("({})", filePath.View());
            }
        }
        _view.hasPath = !_view.filePathText.empty();
        _view.hasStaged = HasUnsavedEdits();
        _view.changedOnDisk = ShowsChangedOnDiskNotice();
        _view.showTree = hasSelection && _builtConfigPresent;
        _view.configMissing = hasSelection && !_builtConfigPresent;
        _view.textMode = _view.showTree && GetDocument() == nullptr;
        _view.textModeNote.clear();
        if (session != nullptr) {
            _view.textModeNote = session->GetTextModeNote();
        }
        _view.reloadConfirmOpen = hasSelection && _showReloadConfirm;
        _view.switchConfirmOpen = hasSelection && _showSwitchConfirm;
        _view.reloadMessage = Format("You have unsaved changes in '{}'.", selected.ToStringView());
        _view.switchMessage = _view.reloadMessage;
        _viewDirty = false;
    }

}  // namespace BECore
