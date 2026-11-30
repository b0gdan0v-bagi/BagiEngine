#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/EditGesture.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/ConfigEditor/ConfigEditCommands.h>
#include <Widgets/ConfigEditor/ConfigTreeDrawer.h>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>
#include <Widgets/ConfigEditor/ReflectedConfigDrawer.h>
#include <Widgets/ConfigEditor/StagedChanges.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <pugixml.hpp>

namespace BECore {

    class ConfigManager;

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
     * @brief The model of the Config Editor asset: the selection, the unsaved edits and the save / reload rules behind a reflected view
     *
     * A selected config opens as reflected objects (`ReflectedConfigDocument`, drawn by `ReflectedConfigDrawer`) when it can, and as the tree of its XML
     * nodes with staged text edits (`ConfigTreeDrawer`) otherwise; both are drawn in the slot `configTree`, registered by `Initialize`. Edits stay in
     * memory until Save; Reload and switching configs ask first when there are some. Both kinds of edits hold node handles into the config's XML, so a
     * change of the selected config under the editor drops them (`DropStagedForChange`) and opens it again. The edits of the open config are steps of a
     * history of the model's own, which `Undo`, `Redo` and `JumpTo` walk. The model is an undo target (`EditorUndoRegistry`): it takes the focus with its
     * window, gives it back when the panel closes, and runs `edit.undo` and `edit.redo` only while it has it.
     *
     * Commands (`EditorCommandIds`): `config.save`, `configEditor.select` (the argument is the name of a loaded config; any other text does nothing),
     * `configEditor.reload` and the four that answer the two popups. The view is rebuilt only when the selection, the number of configs, the unsaved flag or a
     * notice changed, so a steady frame allocates nothing.
     */
    class ConfigEditorPanelModel : public IPanelModel, public SubscriptionHolder, public IUndoTarget {
        BE_CLASS(ConfigEditorPanelModel)
    public:
        ConfigEditorPanelModel() = default;

        /// Subscribes and registers the `editor_state` source and the slot; called once by the widget that hosts the model
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;
        void OnFocusGained() override;
        void OnOpenChanged(bool open) override;

        /**
         * @brief The config of the panel's selection changed under it (the file was edited on disk, or a save / reload ran)
         *
         * The edits hold node handles into the replaced document, so they are dropped and the config is opened again; one line says so when there were any.
         * Not for the panel's own Save and Reload: they ignore the event they cause. A config that is not the selected one changes nothing.
         * @return true when unsaved edits were dropped
         */
        bool DropStagedForChange(PoolString changedConfig);

        /// Whether the panel shows the "changed on disk" line (until the next selection, save or reload of its own)
        [[nodiscard]] bool ShowsChangedOnDiskNotice() const {
            return _showChangedOnDisk;
        }

        /// Whether the selected config has edits a Save would write
        [[nodiscard]] bool HasUnsavedEdits() const;

        /// The selected config with its unsaved flag (`HasUnsavedEdits`), for `editor_state` (`.claude/rules/control-editor-api.md`); nothing with no selection
        void AppendDocuments(Vector<EditorDocumentState>& out);

        /// What a click on the list does without unsaved edits: selects @p name and starts clean
        void SelectConfig(PoolString name);

        /**
         * @brief Writes the edits into the selected config and saves its file; the one path of the Save button and the command
         *
         * The steps stay, so a saved edit can be taken back; a text config that opens as objects after the save loses them. After a save that cannot write
         * the file the config is unsaved until one succeeds.
         */
        void SaveSelectedConfig();

        /**
         * @brief Takes a value of a config edited as text: what the tree hands over on Enter, as one step
         *
         * A value equal to the file's is no staged edit, and the value the field shows already is no step. Nothing for a config edited as objects, or an
         * address that names nothing in the selected one.
         */
        void StageText(const ConfigTextAddress& address, StringView value);

        /// Takes back the last step of the selected config; `NothingToDo` without one
        EditResult Undo();
        EditResult Redo();
        /// Undoes or redoes up to @p position of the history (`CommandHistory::JumpTo`)
        EditResult JumpTo(size_t position) override;

        /// The steps of the selected config; a selection, a reload and a change of the config clear them
        [[nodiscard]] const CommandHistory& GetHistory() const override {
            return _history;
        }

        /// Also in remote mode: the configs are this machine's
        [[nodiscard]] bool TakesSteps() const override {
            return true;
        }

        [[nodiscard]] StringView GetDocumentName() const override {
            return _selectedConfig.ToStringView();
        }

        /// The unsaved edits of a config edited as text: `StageText` and the steps stage into it; a test may stage through it, past the history
        StagedChanges& GetStagedChanges() {
            return _staged;
        }

        /// The selected config as objects, or null while it is edited as text; replaced by a selection, a reload, a change of the config and the save of a text config
        [[nodiscard]] ReflectedConfigDocument* GetDocument() {
            return _document ? &*_document : nullptr;
        }

        /// Works on @p manager instead of CoreManager's (a test over a config folder of its own); null goes back to CoreManager's
        void UseConfigManager(ConfigManager* manager) {
            _configManager = manager;
        }

        [[nodiscard]] const ConfigEditorView& GetView() const {
            return _view;
        }

    private:
        /// One value of the selected config's XML, as an address of a text edit finds it
        struct TextValue {
            String key;  ///< Of `StagedChanges`
            pugi::xml_attribute attribute;
            pugi::xml_node text;  ///< For a text node, with `attribute` empty
        };

        [[nodiscard]] Optional<TextValue> FindTextValue(const ConfigTextAddress& address) const;
        /// Makes @p value what a Save writes there: staged, or nothing staged when the file holds it
        void Stage(const TextValue& at, StringView value);
        [[nodiscard]] bool ApplyEdit(const ConfigEditCommand& command, EditSide side);
        [[nodiscard]] bool ApplyText(const ConfigTextCommand& command, EditSide side);
        ConfigManager& Manager() const;
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void SelectByName(StringView name);
        void RequestReload();
        /// Reads the selected config again; the event this causes is the panel's own
        void ReloadSelectedConfig();
        /// Drops the unsaved edits and the steps, and opens the selected config as it is now
        void ResetEdits();
        void OpenDocument();
        void DrawConfig();
        void RebuildView();

        PoolString _selectedConfig;
        PoolString _pendingSwitchConfig;  // config to switch to after confirming discard

        StagedChanges _staged;
        ConfigTreeDrawer _tree{_staged};
        CommandHistory _history;  // of the open config, in the one mode it is edited in
        EditGesture _gesture;
        Optional<ReflectedConfigDocument> _document;  // holds node handles into the selected config's XML
        ReflectedConfigDrawer _objects;
        String _textModeNote;
        bool _unwritten = false;                  // a save put the edits into the XML and could not write the file
        ConfigManager* _configManager = nullptr;  // null: CoreManager's
        bool _ownWrite = false;                   // set while the panel itself saves or reloads, so it ignores the event it causes
        bool _showChangedOnDisk = false;
        bool _showReloadConfirm = false;
        bool _showSwitchConfirm = false;

        ConfigEditorView _view;
        size_t _builtConfigCount = 0;
        bool _builtConfigPresent = false;
        bool _viewDirty = true;

        // The registrations come last: they end first, while the members their callbacks read are alive
        EditorDocumentsHandle _documents;  // the source of `editor_state`
        PanelSlotHandle _treeSlot;
    };

}  // namespace BECore
