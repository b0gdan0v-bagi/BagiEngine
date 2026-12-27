#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetConfigFiles.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    struct AssetSelectedEvent;

    /// What `ConfigEditorPanel.xml` binds to: the question of a Reload that would drop edits, and the choice after a save refused for a change on disk
    struct ConfigEditorView {
        BE_CLASS(ConfigEditorView)

        BE_REFLECT_FIELD bool reloadConfirmOpen = false;
        BE_REFLECT_FIELD String reloadMessage;
        BE_REFLECT_FIELD bool saveRefusedOpen = false;
        BE_REFLECT_FIELD String saveRefusedMessage;
    };

    /**
     * @brief The model of the config editor: the sessions of the configs, the selected one and the commands about it
     *
     * It has no window of its own: the configs are shown and edited in Files and in the windows of their assets, and the asset of this model hosts its two
     * dialogs alone. It holds the `ConfigDocumentStore`, which whoever else edits configs finds in `ConfigDocumentStoreRegistry`; the `doc_*` control methods
     * edit the same sessions (`ConfigDocumentSource`). Edits stay in memory until Save; Reload asks first when there are some.
     *
     * The file chosen in Files is the selected config (`AssetSelectedEvent`): none for a file that is no `Config` or no loaded one, except that the file of the
     * selected config keeps it, whatever its kind. It asks nothing and discards nothing.
     *
     * Commands (`EditorCommandIds`): `config.save`, `configEditor.saveOverDisk` (after a save refused for a change on disk) and `configEditor.saveRefusedCancel`,
     * which closes the dialog of that refusal; `configEditor.select` (the argument is the name of a loaded config; any other text does nothing; its file is
     * shown in Files), `configEditor.reload` and the two that answer its question.
     */
    class ConfigEditorPanelModel : public IPanelModel, public IAssetConfigFiles, public SubscriptionHolder {
        BE_CLASS(ConfigEditorPanelModel)
    public:
        ConfigEditorPanelModel() = default;

        /// Starts the store and registers it, the `editor_state` source, the document source and the config files of the catalog; called once by the widget that
        /// hosts the model
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        bool RunCommand(StringView id, StringView argument) override;

        /**
         * @brief The config @p changedConfig changed under its session: `ConfigDocumentStore::DropForChange`
         *
         * The store does this by itself on a `ConfigChangedEvent`.
         * @return true when unsaved edits were dropped
         */
        bool DropStagedForChange(PoolString changedConfig);

        /// Whether the selected config lost edits to a change on disk (until the next selection, save or reload of its own)
        [[nodiscard]] bool ShowsChangedOnDiskNotice() const {
            const ConfigDocumentSession* const session = _store.GetSelected();
            return session != nullptr && session->ShowsChangedOnDiskNotice();
        }

        /// Whether the selected config has edits a Save would write
        [[nodiscard]] bool HasUnsavedEdits() const {
            const ConfigDocumentSession* const session = _store.GetSelected();
            return session != nullptr && session->HasUnsavedEdits();
        }

        /// The files of the configs of this editor's manager, which the Files panel lists as `Config`
        void AppendConfigFiles(Vector<PoolString>& out) const override;

        /// For `editor_state` (`.claude/rules/control-editor-api.md`): the selected config with its unsaved flag, and every other session with unsaved edits
        void AppendDocuments(Vector<EditorDocumentState>& out);

        /// What `Initialize` registers for the `doc_*` methods: the configs over the store of this model
        [[nodiscard]] ContentDocumentSource& GetDocumentSource() {
            return _documentSource;
        }

        /**
         * @brief Selects @p name: its session, a new one unless the store keeps one; an empty name selects nothing
         *
         * Asks nothing. The session left stays when it is held, shown or unsaved (`ConfigDocumentStore`).
         */
        void SelectConfig(PoolString name);

        /// The path of the command: `ConfigDocumentSession::Save` of the selected config, and the dialog of the choice when the file changed on disk
        void SaveSelectedConfig();

        /// `ConfigDocumentSession::StageText` of the selected config
        void StageText(const ConfigTextAddress& address, StringView value);

        /// `ConfigDocumentSession::GetStagedChanges` of the selected config, which there must be; a test may stage through it, past the history
        StagedChanges& GetStagedChanges();

        /// The selected config as objects, or null (`ConfigDocumentSession::GetDocument`)
        [[nodiscard]] ReflectedConfigDocument* GetDocument() {
            ConfigDocumentSession* const session = _store.GetSelected();
            return session != nullptr ? session->GetDocument() : nullptr;
        }

        /// The sessions of the open configs
        [[nodiscard]] ConfigDocumentStore& GetStore() {
            return _store;
        }

        /// `ConfigDocumentStore::UseConfigManager`
        void UseConfigManager(ConfigManager* manager);

        [[nodiscard]] const ConfigEditorView& GetView() const {
            return _view;
        }

    private:
        /// The saver of the source of `editor_state`: the session of any config, selected or not
        void SaveDocument(StringView id);
        void SelectByName(StringView name);
        void OnAssetSelected(const AssetSelectedEvent& event);
        void RequestReload();
        void ReloadSelectedConfig();
        /// `configEditor.saveOverDisk`: only for a save that was refused for a change on disk, so that nothing is written over unasked
        void SaveSelectedOverDisk();

        ConfigDocumentStore _store;
        ConfigDocumentSource _documentSource{_store};
        ConfigEditorView _view;

        // The registrations come last: they end first, while the members their callbacks read are alive
        ConfigDocumentStoreHandle _storeHandle;
        EditorDocumentsHandle _documents;  // the source of `editor_state`
        ContentDocumentsHandle _contentDocuments;
        AssetConfigFilesHandle _configFiles;
    };

}  // namespace BECore
