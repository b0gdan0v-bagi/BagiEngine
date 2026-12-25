#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetConfigFiles.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/ConfigEditor/ConfigEditCommands.h>
#include <Widgets/ConfigEditor/ConfigSessionView.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/PanelAssets/PanelSlots.h>

namespace BECore {

    struct AssetSelectedEvent;

    /// A row of the list of loaded configs; `selected` highlights the one the editor shows
    struct ConfigListRow {
        BE_CLASS(ConfigListRow)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD bool selected = false;
    };

    /**
     * @brief What `ConfigEditorPanel.xml` binds to: the selection state of the Config Editor as bools, texts and rows
     *
     * A condition of an asset is one bool (the format has no AND), so every combination the panel shows is a field of its own.
     */
    struct ConfigEditorView {
        BE_CLASS(ConfigEditorView)

        BE_REFLECT_FIELD Vector<ConfigListRow> configs;
        BE_REFLECT_FIELD String configsCount;
        BE_REFLECT_FIELD bool hasSelection = false;
        BE_REFLECT_FIELD bool noSelection = true;
        BE_REFLECT_FIELD String configName;
        /// The file of the selected config in brackets, empty when it has none
        BE_REFLECT_FIELD String filePathText;
        BE_REFLECT_FIELD bool hasPath = false;
        BE_REFLECT_FIELD bool hasStaged = false;
        BE_REFLECT_FIELD bool changedOnDisk = false;
        /// The selected config is loaded: the tree slot shows; `configMissing` is the same selection with no document to show
        BE_REFLECT_FIELD bool showTree = false;
        BE_REFLECT_FIELD bool configMissing = false;
        /// The slot shows the XML tree and not the objects of a reflected type; the note says why
        BE_REFLECT_FIELD bool textMode = false;
        BE_REFLECT_FIELD String textModeNote;
        BE_REFLECT_FIELD bool reloadConfirmOpen = false;
        BE_REFLECT_FIELD bool switchConfirmOpen = false;
        BE_REFLECT_FIELD String reloadMessage;
        BE_REFLECT_FIELD String switchMessage;
    };

    /**
     * @brief The model of the Config Editor asset: the selection and the questions of Reload and of a switch behind a reflected view
     *
     * The panel is a view over the session of the selected config in a `ConfigDocumentStore` of its own: the edits, their steps and the save rules are
     * the session's. The `doc_*` control methods edit the same sessions (`ConfigDocumentSource`), and so does whoever finds the store in
     * `ConfigDocumentStoreRegistry`. The session is drawn by a `ConfigSessionView` in the slot `configTree`, registered by `Initialize`. Edits stay in
     * memory until Save; Reload and switching configs ask first when there are some, unless a window keeps showing the config left. The model is an undo
     * target (`EditorUndoRegistry`): it takes the focus with its window, gives it back when the panel closes, and runs `edit.undo` and `edit.redo` only while it has it.
     *
     * The file chosen in Files is the selected config (`AssetSelectedEvent`): none for a file that is no `Config` or no loaded one. It asks nothing and
     * discards nothing.
     *
     * Commands (`EditorCommandIds`): `config.save`, `configEditor.select` (the argument is the name of a loaded config; any other text does nothing),
     * `configEditor.reload` and the four that answer the two popups. The view is rebuilt only when the selection, the number of configs, the unsaved flag,
     * the open document or a notice changed, so a steady frame allocates nothing.
     */
    class ConfigEditorPanelModel : public IPanelModel, public IUndoTarget, public IAssetConfigFiles, public SubscriptionHolder {
        BE_CLASS(ConfigEditorPanelModel)
    public:
        ConfigEditorPanelModel() = default;

        /// Starts the store and registers it, the `editor_state` source, the document source, the config files of the catalog and the slot; called once by the widget that hosts the model
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;
        void OnFocusGained() override;
        void OnOpenChanged(bool open) override;

        /**
         * @brief The config @p changedConfig changed under its session: `ConfigDocumentStore::DropForChange`, and the view follows
         *
         * The store does this by itself on a `ConfigChangedEvent`.
         * @return true when unsaved edits were dropped
         */
        bool DropStagedForChange(PoolString changedConfig);

        /// Whether the panel shows the "changed on disk" line (until the next selection, save or reload of its own)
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
         * @brief What a click on the list does without unsaved edits: shows the session of @p name, a new one unless the store keeps one
         *
         * Asks nothing. The session left stays when it is held, shown or unsaved (`ConfigDocumentStore`).
         */
        void SelectConfig(PoolString name);

        /// The one path of the Save button and the command: `ConfigDocumentSession::Save` of the selected config
        void SaveSelectedConfig();

        /// `ConfigDocumentSession::StageText` of the selected config: what the tree hands over on Enter
        void StageText(const ConfigTextAddress& address, StringView value);

        /// Takes back the last step of the selected config; `NothingToDo` without one
        EditResult Undo();
        EditResult Redo();
        /// Undoes or redoes up to @p position of the history (`CommandHistory::JumpTo`)
        EditResult JumpTo(size_t position) override;

        /// The steps of the selected config, empty with no selection
        [[nodiscard]] const CommandHistory& GetHistory() const override {
            const ConfigDocumentSession* const session = _store.GetSelected();
            return session != nullptr ? session->GetHistory() : _noHistory;
        }

        /// Also in remote mode: the configs are this machine's
        [[nodiscard]] bool TakesSteps() const override {
            return true;
        }

        [[nodiscard]] StringView GetDocumentName() const override {
            return _store.GetSelectedName().ToStringView();
        }

        /// `ConfigDocumentSession::GetStagedChanges` of the selected config, which there must be; a test may stage through it, past the history
        StagedChanges& GetStagedChanges();

        /// The selected config as objects, or null (`ConfigDocumentSession::GetDocument`)
        [[nodiscard]] ReflectedConfigDocument* GetDocument() {
            ConfigDocumentSession* const session = _store.GetSelected();
            return session != nullptr ? session->GetDocument() : nullptr;
        }

        /// The sessions of the open configs; the panel shows the selected one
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
        void DrawConfig();
        void RebuildView();

        ConfigDocumentStore _store;
        // A client's write changes what the view shows without moving any of what `Update` compares, so it asks for the view again
        ConfigDocumentSource _documentSource{_store, [this] { _viewDirty = true; }};
        PoolString _pendingSwitchConfig;  // config to switch to after confirming discard

        ConfigSessionView _sessionView;  // of the selected session, in the slot
        CommandHistory _noHistory;       // what `GetHistory` answers with no selection
        bool _showReloadConfirm = false;
        bool _showSwitchConfirm = false;

        ConfigEditorView _view;
        size_t _builtConfigCount = 0;
        bool _builtConfigPresent = false;
        uint32_t _builtOpenCount = 0;
        bool _viewDirty = true;

        // The registrations come last: they end first, while the members their callbacks read are alive
        ConfigDocumentStoreHandle _storeHandle;
        EditorDocumentsHandle _documents;  // the source of `editor_state`
        ContentDocumentsHandle _contentDocuments;
        AssetConfigFilesHandle _configFiles;
        PanelSlotHandle _treeSlot;
    };

}  // namespace BECore
