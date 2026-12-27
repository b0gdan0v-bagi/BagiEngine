#include "ConfigEditorPanelModel.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/ConfigEditorPanelModel.gen.hpp>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    void ConfigEditorPanelModel::Initialize() {
        _store.Initialize();
        // The documents of the content roots a game registered are configs of the list; the manager does not load them itself
        _store.GetConfigManager().LoadContentRoots();
        _storeHandle = ConfigDocumentStoreRegistry::GetInstance().Register(_store);
        _documents = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendDocuments(out); }, [this](StringView id) { SaveDocument(id); });
        _contentDocuments = CoreManager::GetContentDocuments().Add(_documentSource);
        _configFiles = AssetConfigFilesRegistry::GetInstance().Register(*this);
        Subscribe<AssetSelectedEvent, &ConfigEditorPanelModel::OnAssetSelected>(this);
    }

    TypedRef ConfigEditorPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ConfigEditorPanelModel::UseConfigManager(ConfigManager* manager) {
        _store.UseConfigManager(manager);
        _view.reloadConfirmOpen = false;
        _view.saveRefusedOpen = false;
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
        }
    }

    bool ConfigEditorPanelModel::DropStagedForChange(PoolString changedConfig) {
        return _store.DropForChange(changedConfig);
    }

    void ConfigEditorPanelModel::SelectConfig(PoolString name) {
        if (name != _store.GetSelectedName()) {
            // A question about the config left has nothing to answer any more
            _view.reloadConfirmOpen = false;
            _view.saveRefusedOpen = false;
        }
        _store.Select(name);
    }

    void ConfigEditorPanelModel::ReloadSelectedConfig() {
        _view.saveRefusedOpen = false;
        if (ConfigDocumentSession* const session = _store.GetSelected()) {
            session->Reload();
        }
    }

    void ConfigEditorPanelModel::SaveSelectedConfig() {
        _view.saveRefusedOpen = false;
        if (ConfigDocumentSession* const session = _store.GetSelected(); session != nullptr && !session->Save() && session->OffersSaveOverDisk()) {
            _view.saveRefusedMessage = Format("'{}' changed on disk since it was read.", session->GetName().ToStringView());
            _view.saveRefusedOpen = true;
        }
    }

    void ConfigEditorPanelModel::SaveSelectedOverDisk() {
        _view.saveRefusedOpen = false;
        if (ConfigDocumentSession* const session = _store.GetSelected(); session != nullptr && session->OffersSaveOverDisk()) {
            session->SaveOverDisk();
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

    void ConfigEditorPanelModel::SelectByName(StringView name) {
        ConfigManager& configManager = _store.GetConfigManager();
        // The name comes from a file or a control request: it is matched against the loaded configs and never interned
        for (const PoolString config : configManager.GetAllConfigNames()) {
            if (config.ToStringView() != name) {
                continue;
            }
            SelectConfig(config);
            const EditorDocumentState file = MakeConfigDocument(configManager, EditorDocumentKind::Config, name, false, config);
            if (!file.path.empty()) {
                AssetRevealRequestEvent::Emit(PoolString::Intern(file.path));
            }
            return;
        }
    }

    void ConfigEditorPanelModel::OnAssetSelected(const AssetSelectedEvent& event) {
        const PoolString ofFile = FindConfigOfFile(_store.GetConfigManager(), event.path.ToStringView());
        // A config with another inspector (the scene file, a screen) is selected by name, and the file it is then shown as is no `Config`
        if (!ofFile.Empty() && ofFile == _store.GetSelectedName()) {
            return;
        }
        SelectConfig(event.kind == AssetKind::Config ? ofFile : PoolString{});
    }

    void ConfigEditorPanelModel::RequestReload() {
        const PoolString selected = _store.GetSelectedName();
        if (selected.Empty()) {
            return;
        }
        if (!HasUnsavedEdits()) {
            ReloadSelectedConfig();
        } else {
            _view.reloadMessage = Format("You have unsaved changes in '{}'.", selected.ToStringView());
            _view.reloadConfirmOpen = true;
        }
    }

    bool ConfigEditorPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kConfigSave)) {
            // Another editor of the configs is what the person looks at, and saves its own
            if (_store.IsSaveClaimed()) {
                return false;
            }
            // The rule of the Save button: a config is selected and has unsaved edits
            if (HasUnsavedEdits()) {
                SaveSelectedConfig();
            }
        } else if (is(EditorCommandIds::kConfigEditorSaveOverDisk)) {
            if (_store.IsSaveClaimed()) {
                return false;
            }
            SaveSelectedOverDisk();
        } else if (is(EditorCommandIds::kConfigEditorSaveRefusedCancel)) {
            _view.saveRefusedOpen = false;
        } else if (is(EditorCommandIds::kConfigEditorSelect)) {
            SelectByName(argument);
        } else if (is(EditorCommandIds::kConfigEditorReload)) {
            RequestReload();
        } else if (is(EditorCommandIds::kConfigEditorReloadDiscard)) {
            _view.reloadConfirmOpen = false;
            ReloadSelectedConfig();
        } else if (is(EditorCommandIds::kConfigEditorReloadCancel)) {
            _view.reloadConfirmOpen = false;
        } else {
            return false;
        }
        return true;
    }

}  // namespace BECore
