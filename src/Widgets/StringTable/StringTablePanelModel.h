#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/StringTable/StringTableDocument.h>
#include <Widgets/StringTable/StringTableSlot.h>
#include <cstdint>

namespace BECore {

    class ConfigManager;
    class FileSystem;
    class UIStrings;

    /// A content file that names a key, as the cells of a row
    struct StringTablePlaceRow {
        BE_CLASS(StringTablePlaceRow)

        BE_REFLECT_FIELD String key;
        BE_REFLECT_FIELD String path;
        /// What a rename does with the place, or why it did not rewrite it
        BE_REFLECT_FIELD String note;
    };

    /// What the String Table panel's asset binds to
    struct StringTablePanelView {
        BE_CLASS(StringTablePanelView)

        /// There is a table to show; `message` says why not
        BE_REFLECT_FIELD bool loaded = false;
        BE_REFLECT_FIELD String message;
        /// The languages of the running table and the one it shows; a choice is written into `languageIndex`
        BE_REFLECT_FIELD Vector<String> languages;
        BE_REFLECT_FIELD int32_t languageIndex = 0;
        BE_REFLECT_FIELD String search;
        BE_REFLECT_FIELD bool onlyMissing = false;
        BE_REFLECT_FIELD bool onlyDiffering = false;
        BE_REFLECT_FIELD bool dirty = false;
        /// There are edits, one a cell still holds among them: Save and Revert have something to do
        BE_REFLECT_FIELD bool canSave = false;
        /// The checkbox of the viewport's text-fit highlight, which is on while the panel is open with the box checked
        BE_REFLECT_FIELD bool highlightFit = false;
        /// The file was changed by someone else and read again, without the edits there were
        BE_REFLECT_FIELD bool changedOnDisk = false;
        /// The name `stringTable.addKey` and `stringTable.renameKey` take
        BE_REFLECT_FIELD String keyInput;
        BE_REFLECT_FIELD bool hasSelection = false;
        BE_REFLECT_FIELD String selectedKey;
        /// The selected key is plain, so `stringTable.makePlural` has something to do
        BE_REFLECT_FIELD bool canMakePlural = false;
        /// The places that name the selected key in the files as they are now
        BE_REFLECT_FIELD Vector<StringTablePlaceRow> references;
        BE_REFLECT_FIELD bool hasReferences = false;
        /// The deletion of a key that content files name waits for `stringTable.deleteConfirm`
        BE_REFLECT_FIELD bool confirmDelete = false;
        BE_REFLECT_FIELD String deleteMessage;
        /// The places the renames of the last Save did not rewrite
        BE_REFLECT_FIELD Vector<StringTablePlaceRow> leftPlaces;
        BE_REFLECT_FIELD bool hasLeftPlaces = false;
    };

    /// A row of the table that the search and the filters let through: a plain key once, a plural one once per form its languages take
    struct StringTableShownRow {
        size_t row = 0;  ///< of StringTablePanelModel::GetDocument()
        Optional<UIPluralCategory> form;
        bool missing = false;
        bool differs = false;
    };

    /**
     * @brief The model of the String Table panel asset: `config/UIStrings.xml` with staged edits, shown in the running table
     *
     * What reaches the running table and when, what Save refuses and what a change of the file does: `CLAUDE.md` of this
     * folder, "The panel". Commands, which the widget passes only while the panel is open: `stringTable.select` (the argument is
     * a key), `stringTable.save`, `stringTable.revert`, `stringTable.addKey` and `stringTable.renameKey` (the name is the view's
     * `keyInput`), `stringTable.deleteKey`, `stringTable.makePlural`; the last three act on the selected key, and a deletion of a
     * key that content files name asks first (`stringTable.deleteConfirm`, `stringTable.deleteCancel`). The cells are the slot `stringTable`
     * (`StringTableSlot`). A settled frame allocates nothing.
     */
    class StringTablePanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(StringTablePanelModel)
    public:
        StringTablePanelModel() = default;
        /// Gives the running table back the file's strings and the language it had before the panel chose one
        ~StringTablePanelModel() override;

        /// What the model works on; `CoreManager`'s unless a test sets others before `Initialize`. They must outlive the model
        void SetServices(ConfigManager& configs, const FileSystem& files, UIStrings& table);

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;
        void OnOpenChanged(bool open) override;

        /// The controls of the asset write `languageIndex`, `search`, `onlyMissing`, `onlyDiffering` and `keyInput`
        [[nodiscard]] StringTablePanelView& GetView() {
            return _view;
        }
        [[nodiscard]] const StringTableDocument& GetDocument() const {
            return _document;
        }
        /// Made again by `Update` and the commands, not by SetText(): the drawer of the cells walks it while it commits one
        [[nodiscard]] const Vector<StringTableShownRow>& GetShownRows() const {
            return _shownRows;
        }

        /// What the running table got from the file and the edits, each (language, key) once
        [[nodiscard]] const Vector<Pair<PoolString, String>>& GetTableStrings() const {
            return _tableStrings;
        }

        /// The commit of a cell: @p row and @p language are of GetDocument(), @p form that of the shown row
        void SetText(size_t row, size_t language, StringView text, Optional<UIPluralCategory> form = std::nullopt);

    private:
        /// Reads the file into the document, dropping every edit. @p showInTable puts what was read into the running table
        void Load(bool showInTable);
        /// The text of the table's file into @p text; the result says why there is none and is empty when there is one
        [[nodiscard]] String ReadTableText(String& text) const;
        /// Whether the file is no longer what the document was loaded from
        [[nodiscard]] bool HasFileMoved() const;

        void Save();
        void Revert();
        void AddKey();
        void RenameSelected();
        void MakeSelectedPlural();
        /// DeleteSelected() at once for a key no content file or script names, else the view asks
        void RequestDelete();
        void DeleteSelected();
        void Select(StringView key);
        void ClearSelection();
        /// The view's selection and its places, after the document or the files changed
        void RefreshSelection();
        void OnEdited();

        /// The name the running table has the row's strings under; nothing while a renamed key still holds that name there
        [[nodiscard]] Optional<StringView> RunningKey(size_t row) const;
        /// Puts the cell into the running table as the document has it now
        void Preview(size_t row, size_t language);
        /// Takes the strings of @p file as what the running table holds of it, and puts them there when @p set
        void TakeFileStrings(const StringTableDocument& file, bool set);
        /// Removes what the running table got from the file and the edits, then puts @p file there
        void ShowInTable(const StringTableDocument& file);
        /// ShowInTable() for the text of a file that was read before, when it is a table at all
        void ShowTextInTable(StringView fileText);

        void SyncLanguage();
        /// Tells the viewport when the highlight is to go on or off
        void SendHighlight(bool on);
        void RebuildRowsIfStale();
        void AppendDocuments(Vector<EditorDocumentState>& out) const;
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);

        ConfigManager* _configs = nullptr;
        const FileSystem* _files = nullptr;
        UIStrings* _table = nullptr;

        StringTableDocument _document;
        String _loadedText;
        StringTablePanelView _view;
        String _selected;
        /// The list behind GetTableStrings()
        Vector<Pair<PoolString, String>> _tableStrings;

        Vector<StringTableShownRow> _shownRows;
        /// Moves with every change of the document
        uint64_t _revision = 0;
        uint64_t _shownRevision = 0;
        String _shownSearch;
        bool _shownOnlyMissing = false;
        bool _shownOnlyDiffering = false;

        Vector<PoolString> _languageIds;
        /// The language the table had before the panel first chose one, and the one it chose last
        Optional<PoolString> _languageBefore;
        PoolString _languageChosen;
        int32_t _shownLanguageIndex = 0;

        /// Save is at work: the event of its write is not a change from elsewhere, and `editor_state` is asked about the others
        bool _saving = false;
        bool _open = false;
        bool _highlightSent = false;
        StringTableSlot _slot{*this};
        EditorDocumentsHandle _documents;  // the source of `editor_state`, ends with the model
    };

}  // namespace BECore
