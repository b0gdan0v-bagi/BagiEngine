#pragma once

#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/ThemeEditor/ThemeDocument.h>
#include <Widgets/ThemeEditor/ThemeEditorSlot.h>
#include <cstdint>

namespace BECore {

    class ConfigManager;
    class FileSystem;
    class UIThemes;

    /// A row of the contrast table: a declared pair in the shown theme
    struct ThemeEditorPairRow {
        BE_CLASS(ThemeEditorPairRow)

        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD String on;
        /// The ratio the colours give, empty when a token has no colour in the theme
        BE_REFLECT_FIELD String ratio;
        BE_REFLECT_FIELD String min;
        BE_REFLECT_FIELD bool passes = false;
        /// `Pass`, `Fail`, or the token that has no colour
        BE_REFLECT_FIELD String result;
    };

    /// What the Theme Editor panel's asset binds to
    struct ThemeEditorPanelView {
        BE_CLASS(ThemeEditorPanelView)

        /// There is a file to show; `message` says why not
        BE_REFLECT_FIELD bool loaded = false;
        BE_REFLECT_FIELD String message;
        /// The themes of the file and the one shown; a choice is written into `themeIndex`
        BE_REFLECT_FIELD Vector<String> themes;
        BE_REFLECT_FIELD int32_t themeIndex = 0;
        BE_REFLECT_FIELD bool dirty = false;
        BE_REFLECT_FIELD bool canSave = false;
        /// The file was changed by someone else and read again, without the edits there were
        BE_REFLECT_FIELD bool changedOnDisk = false;
        /// The id `themeEditor.duplicate` gives the copy of the shown theme
        BE_REFLECT_FIELD String newThemeName;
        BE_REFLECT_FIELD bool hasPairs = false;
        /// The declared pairs of the shown theme that miss their minimum
        BE_REFLECT_FIELD int32_t failingCount = 0;
        BE_REFLECT_FIELD Vector<ThemeEditorPairRow> pairs;
    };

    /**
     * @brief The model of the Theme Editor panel asset: `config/UIThemes.xml` with staged edits, shown in the running table
     *
     * What reaches the running table and when, what Save refuses and what a change of the file does: `CLAUDE.md` of this folder,
     * "The panel". Commands, which the widget passes only while the panel is open: `themeEditor.save`, `themeEditor.revert`,
     * `themeEditor.duplicate` (the name is the view's `newThemeName`) and `themeEditor.setColor` (a token and a colour as the
     * argument). The tokens of the shown theme are the slot `themeTokens`. A settled frame allocates nothing.
     */
    class ThemeEditorPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(ThemeEditorPanelModel)
    public:
        ThemeEditorPanelModel() = default;
        /// Gives the running table the file's colours back and the theme it had before the panel chose one
        ~ThemeEditorPanelModel() override;

        /// What the model works on; `CoreManager`'s unless a test sets others before `Initialize`. They must outlive the model
        void SetServices(ConfigManager& configs, const FileSystem& files, UIThemes& table);

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;
        void OnOpenChanged(bool open) override;

        /// The controls of the asset write `themeIndex` and `newThemeName`
        [[nodiscard]] ThemeEditorPanelView& GetView() {
            return _view;
        }
        [[nodiscard]] const ThemeDocument& GetDocument() const {
            return _document;
        }
        /// The theme the panel shows, empty when the file has none
        [[nodiscard]] PoolString GetShownTheme() const {
            return _shown;
        }
        /// Moves with every change of the document; the tokens of the shown theme are drawn again when it or GetShownTheme() moved
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

        /// Sets @p token of the shown theme, in the document and in the running table. Refused for a token no theme of the file has
        bool SetColor(StringView token, const Color& color);

    private:
        /// What Load() does with the running table
        enum class Show {
            Nothing,    ///< the game's table is as the game made it
            Touched,    ///< the colours and themes the panel put there are made the file's again
            WholeFile,  ///< and every colour of the file is set: someone else changed it
        };

        /// Reads the file into the document, dropping every edit
        void Load(Show show);
        /// The text of the file into @p text; the result says why there is none and is empty when there is one
        [[nodiscard]] String ReadFileText(String& text) const;
        /// Whether the file is no longer what the document was loaded from
        [[nodiscard]] bool HasFileMoved() const;

        void Save();
        void Revert();
        void Duplicate();
        void SetColorFromArgument(StringView argument);
        void OnEdited();

        /// Sets the colour in the running table and notes it (and the theme, when the table had none) for ShowInTable()
        void SetInTable(PoolString theme, StringView token, const Color& color);
        /// Gives every colour and theme the panel put into the running table the value @p file has, or removes it when @p file has none; every colour of @p file
        /// before that when @p wholeFile
        void ShowInTable(const ThemeDocument& file, bool wholeFile);
        /// ShowInTable() of the touched ones for the text of a file that was read before
        void ShowTextInTable(StringView fileText);

        /// Makes @p theme the running table's current theme and the shown one
        void ChooseTheme(PoolString theme);
        /// Puts the theme back that was current before the panel chose one, unless the game chose another since
        void RestoreTheme();
        void SyncTheme();
        void RebuildRowsIfStale();
        void AppendDocuments(Vector<EditorDocumentState>& out) const;
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);

        ConfigManager* _configs = nullptr;
        const FileSystem* _files = nullptr;
        UIThemes* _table = nullptr;

        ThemeDocument _document;
        String _loadedText;
        ThemeEditorPanelView _view;
        /// The colours the panel put into the running table, and the themes it made there
        Vector<Pair<PoolString, PoolString>> _touched;
        Vector<PoolString> _createdThemes;

        /// Moves with every change of the document
        uint64_t _revision = 0;
        uint64_t _rowsRevision = 0;
        PoolString _rowsTheme;

        Vector<PoolString> _themeIds;
        PoolString _shown;
        /// The running table's current theme the last time the panel looked: a change of it is the game's, and the panel follows
        PoolString _seenTheme;
        int32_t _shownIndex = 0;
        /// The theme the table had before the panel first chose one, and the one it chose last
        Optional<PoolString> _themeBefore;
        PoolString _themeChosen;

        /// Save is at work: the event of its write is not a change from elsewhere, and `editor_state` is asked about the others
        bool _saving = false;
        bool _open = false;
        EditorDocumentsHandle _documents;  // the source of `editor_state`, ends with the model
        ThemeEditorSlot _slot{*this};
    };

}  // namespace BECore
