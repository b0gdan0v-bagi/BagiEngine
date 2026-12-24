#include "StringTablePanelModel.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextCoverage.h>
#include <BECore/UI/UIStringGlyphs.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>
#include <Generated/StringTablePanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/StringTable/StringReferences.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto config = "UIStrings"_intern;
        };

        constexpr StringView kTableFile = "config/UIStrings.xml";

        /// Sets what the cell holds in @p table under @p key; false when it took nothing
        bool PutInTable(UIStrings& table, const StringTableDocument& file, size_t row, size_t language, StringView key) {
            const PoolString id = file.GetLanguages()[language];
            if (const Optional<StringView> text = file.GetText(row, language)) {
                return table.Set(id, key, *text);
            }
            bool put = false;
            const UIPlural::Categories forms = file.GetForms(row, language);
            for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                if ((forms & UIPlural::Bit(category)) != 0) {
                    put = table.SetPlural(id, key, category, *file.GetText(row, language, category)) || put;
                }
            }
            return put;
        }

        /// The problems of every text and form of @p file with the fonts the app draws with (FindUIStringGlyphProblem), by key and then by language
        Vector<String> FindGlyphProblems(const StringTableDocument& file) {
            const TextCoverage coverage(CoreManager::GetFontAtlasLibrary().GetSettings());
            Vector<String> problems;
            for (size_t row = 0; row < file.GetRowCount(); ++row) {
                for (size_t language = 0; language < file.GetLanguages().size(); ++language) {
                    const auto check = [&](Optional<UIPluralCategory> form) {
                        const Optional<StringView> text = file.GetText(row, language, form);
                        if (!text) {
                            return;
                        }
                        if (Optional<String> problem = FindUIStringGlyphProblem(coverage, file.GetLanguages()[language].ToStringView(), file.GetKey(row), *text, form)) {
                            problems.push_back(eastl::move(*problem));
                        }
                    };
                    const UIPlural::Categories forms = file.GetForms(row, language);
                    if (forms == 0) {
                        check(std::nullopt);
                        continue;
                    }
                    for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                        if ((forms & UIPlural::Bit(category)) != 0) {
                            check(category);
                        }
                    }
                }
            }
            return problems;
        }

        void FillPlaces(Vector<StringTablePlaceRow>& rows, bool& hasRows, const Vector<StringUse>& uses) {
            rows.clear();
            for (const StringUse& use : uses) {
                String note;
                switch (use.mark) {
                    case StringUseMark::Rewritten:
                        note = "a rename rewrites it";
                        break;
                    case StringUseMark::Listed:
                        note = use.problem.empty() ? String{"listed only"} : "not rewritten: {}"_format(use.problem);
                        break;
                    case StringUseMark::BareValue:
                        note = "listed only: an attribute is the key";
                        break;
                }
                StringTablePlaceRow& row = rows.emplace_back();
                row.key = use.key;
                row.path = use.path;
                row.note = eastl::move(note);
            }
            hasRows = !rows.empty();
        }

    }  // namespace

    StringTablePanelModel::~StringTablePanelModel() {
        SendHighlight(false);
        if (_table == nullptr) {
            return;
        }
        if (_document.IsDirty()) {
            ShowTextInTable(_loadedText);
        }
        // A language the game chose since is the game's
        if (_languageBefore && _table->GetLanguage() == _languageChosen) {
            _table->SetLanguage(*_languageBefore);
        }
    }

    void StringTablePanelModel::SetServices(ConfigManager& configs, const FileSystem& files, UIStrings& table) {
        _configs = &configs;
        _files = &files;
        _table = &table;
    }

    void StringTablePanelModel::Initialize() {
        if (_table == nullptr) {
            SetServices(CoreManager::GetConfigManager(), CoreManager::GetFileSystem(), CoreManager::GetUIStrings());
        }
        Subscribe<ConfigEvents::ConfigChangedEvent, &StringTablePanelModel::OnConfigChanged>(this);
        // The running table was loaded by the game, which may have set strings of its own since: nothing is put there
        Load(false);
        _documents = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendDocuments(out); },
                                                           [this](StringView) {
                                                               _slot.CommitPending();
                                                               Save();
                                                           });
        _slot.Register();
    }

    TypedRef StringTablePanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void StringTablePanelModel::Update() {
        SyncLanguage();
        RebuildRowsIfStale();
        _view.canSave = _view.dirty || _slot.HasPendingChange();
        SendHighlight(_open && _view.highlightFit);
    }

    bool StringTablePanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        // A cell that still holds its text goes into the document before a command that reads it; a Revert drops it
        if (is(EditorCommandIds::kStringTableSave) || is(EditorCommandIds::kStringTableAddKey) || is(EditorCommandIds::kStringTableRenameKey) || is(EditorCommandIds::kStringTableDeleteKey) ||
            is(EditorCommandIds::kStringTableMakePlural)) {
            _slot.CommitPending();
        }
        if (is(EditorCommandIds::kStringTableSelect)) {
            Select(argument);
        } else if (is(EditorCommandIds::kStringTableSave)) {
            Save();
        } else if (is(EditorCommandIds::kStringTableRevert)) {
            Revert();
        } else if (is(EditorCommandIds::kStringTableAddKey)) {
            AddKey();
        } else if (is(EditorCommandIds::kStringTableRenameKey)) {
            RenameSelected();
        } else if (is(EditorCommandIds::kStringTableDeleteKey)) {
            RequestDelete();
        } else if (is(EditorCommandIds::kStringTableMakePlural)) {
            MakeSelectedPlural();
        } else if (is(EditorCommandIds::kStringTableDeleteConfirm)) {
            if (_view.confirmDelete) {
                DeleteSelected();
            }
        } else if (is(EditorCommandIds::kStringTableDeleteCancel)) {
            _view.confirmDelete = false;
        } else {
            return false;
        }
        Update();
        return true;
    }

    void StringTablePanelModel::OnOpenChanged(bool open) {
        _open = open;
        SendHighlight(open && _view.highlightFit);
        if (!open) {
            _slot.CommitPending();
            _view.confirmDelete = false;
            return;
        }
        if (!_document.IsDirty() && HasFileMoved()) {
            Load(true);
        } else {
            // The content files may have changed while the panel was closed
            RefreshSelection();
        }
    }

    void StringTablePanelModel::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        // An edit of the cached document that is not on disk yet is no change of the file
        if (event.name != Names::config || _saving || !HasFileMoved()) {
            return;
        }
        FillPlaces(_view.leftPlaces, _view.hasLeftPlaces, {});
        Load(true);
        _view.changedOnDisk = true;
    }

    String StringTablePanelModel::ReadTableText(String& text) const {
        if (!_configs->HasConfig(Names::config)) {
            const Path file = _files->ResolvePath(kTableFile);
            if (file.Empty()) {
                return "There is no {}: this app has no string table"_format(kTableFile);
            }
            // The config manager did not take it: the file's own fault is told when it has one
            StringTableDocument probe;
            String error;
            if (const std::expected<String, String> read = ReadTextFile(file.View()); read && !probe.Load(*read, error)) {
                return "{}: {}"_format(kTableFile, error);
            }
            return "{} is not a loaded config: restart the editor to read it"_format(kTableFile);
        }
        if (_configs->IsBinaryConfig(Names::config)) {
            return String{"The string table is cooked (.bin): it is edited in the XML sources"};
        }
        std::expected<String, String> read = ReadTextFile(_configs->GetConfigFilePath(Names::config).View());
        if (!read) {
            return "{}: {}"_format(kTableFile, read.error());
        }
        text = eastl::move(*read);
        return String{};
    }

    bool StringTablePanelModel::HasFileMoved() const {
        String text;
        return !ReadTableText(text).empty() || !_view.loaded || text != _loadedText;
    }

    void StringTablePanelModel::Load(bool showInTable) {
        const String previous = eastl::move(_loadedText);
        _loadedText.clear();
        String text;
        String error = ReadTableText(text);
        _view.loaded = error.empty() && _document.Load(text, error);
        if (_view.loaded) {
            _view.message.clear();
            _loadedText = eastl::move(text);
            if (showInTable) {
                ShowInTable(_document);
            } else {
                TakeFileStrings(_document, false);
            }
        } else {
            _view.message = eastl::move(error);
            // A text that is no table leaves the document empty
            String ignored;
            _document.Load({}, ignored);
            if (showInTable) {
                ShowTextInTable(previous);
            }
        }
        _slot.DropPending();
        _view.confirmDelete = false;
        _view.dirty = false;
        _view.changedOnDisk = false;
        ++_revision;
        RefreshSelection();
    }

    void StringTablePanelModel::Save() {
        if (!_view.loaded || !_document.IsDirty()) {
            return;
        }
        // The text is patched from the bytes that were read: writing it over other bytes would lose their change
        if (HasFileMoved()) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {} changed on disk since it was read, Revert reads it again"_format(kTableFile));
            return;
        }
        String text;
        String error;
        if (!_document.BuildText(text, error)) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {}"_format(error));
            return;
        }
        // The whole table, not the edits alone: the whole file is written, and a document save holds it to the same check
        if (const Vector<String> problems = FindGlyphProblems(_document); !problems.empty()) {
            const String more = problems.size() > 1 ? " (and {} more)"_format(problems.size() - 1) : String{};
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {}{}"_format(problems.front(), more));
            return;
        }
        const Vector<StringTableDocument::Rename> renames = _document.GetRenames();
        // Asked before the write, whose event the other panels answer. This panel's own row is left out meanwhile (`_saving`):
        // the first row of a file wins, and it would hide another editor's
        _saving = true;
        const Vector<EditorDocumentState> documents = CoreManager::GetEditorDocuments().Collect();
        const auto isHeld = [&documents](StringView path) {
            return eastl::any_of(documents.begin(), documents.end(), [path](const EditorDocumentState& document) { return document.dirty && StringView{document.path} == path; });
        };
        // The write would make that editor drop its edits of the table
        if (isHeld(kTableFile)) {
            _saving = false;
            EditorToastEvent::Emit(
                ToastLevel::Error,
                "Not saved: {} has unsaved edits in the Config Editor or of a control client. Discard them there: saving them there drops the edits of this panel"_format(kTableFile));
            return;
        }
        const bool saved = _configs->SaveConfigText(Names::config, text);
        _saving = false;
        if (!saved) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {} was not written, the log says why"_format(kTableFile));
            return;
        }
        // The table first: an instance that takes a rewritten node file resolves the new keys
        Load(true);

        Vector<StringUse> left = RenameStringReferences(*_files, *_configs, renames, isHeld);
        left.erase(eastl::remove_if(left.begin(), left.end(), [](const StringUse& use) { return use.mark == StringUseMark::Rewritten; }), left.end());
        FillPlaces(_view.leftPlaces, _view.hasLeftPlaces, left);
        RefreshSelection();
    }

    void StringTablePanelModel::Revert() {
        // A renamed key is selected under the name it gets back
        if (const Optional<size_t> row = _document.FindRow(_selected); row && !_document.GetFileKey(*row).empty()) {
            _selected = String{_document.GetFileKey(*row)};
        }
        FillPlaces(_view.leftPlaces, _view.hasLeftPlaces, {});
        Load(true);
    }

    void StringTablePanelModel::AddKey() {
        if (!_view.loaded) {
            return;
        }
        String error;
        if (!_document.AddKey(_view.keyInput, error)) {
            EditorToastEvent::Emit(ToastLevel::Error, eastl::move(error));
            return;
        }
        Preview(_document.GetRowCount() - 1, _document.GetDefaultLanguage());
        _selected = _view.keyInput;
        _view.keyInput.clear();
        OnEdited();
        RefreshSelection();
    }

    void StringTablePanelModel::RenameSelected() {
        const Optional<size_t> row = _document.FindRow(_selected);
        if (!row || _view.keyInput == _selected) {
            return;
        }
        // The running table keeps a key of the file until Save: the references still name it. An added key is only the edits', so it moves
        const bool added = _document.GetFileKey(*row).empty();
        const Optional<StringView> running = added ? RunningKey(*row) : std::nullopt;
        const String previous = running ? String{*running} : String{};
        String error;
        if (!_document.RenameKey(*row, _view.keyInput, error)) {
            EditorToastEvent::Emit(ToastLevel::Error, eastl::move(error));
            return;
        }
        if (added) {
            for (size_t language = 0; language < _document.GetLanguages().size(); ++language) {
                if (_document.HasString(*row, language)) {
                    _table->Remove(_document.GetLanguages()[language], previous);
                    Preview(*row, language);
                }
            }
        }
        _selected = _view.keyInput;
        _view.keyInput.clear();
        OnEdited();
        RefreshSelection();
    }

    void StringTablePanelModel::MakeSelectedPlural() {
        const Optional<size_t> row = _document.FindRow(_selected);
        if (!row) {
            return;
        }
        String error;
        if (!_document.MakePlural(*row, error)) {
            EditorToastEvent::Emit(ToastLevel::Error, eastl::move(error));
            return;
        }
        for (size_t language = 0; language < _document.GetLanguages().size(); ++language) {
            Preview(*row, language);
        }
        OnEdited();
        RefreshSelection();
    }

    void StringTablePanelModel::RequestDelete() {
        if (!_view.hasReferences) {
            DeleteSelected();
            return;
        }
        _view.deleteMessage = "Places that name {}: {}. Without the key they have no text."_format(_view.selectedKey, _view.references.size());
        _view.confirmDelete = true;
    }

    void StringTablePanelModel::DeleteSelected() {
        _view.confirmDelete = false;
        const Optional<size_t> row = _document.FindRow(_selected);
        if (!row) {
            return;
        }
        if (const Optional<StringView> running = RunningKey(*row); running && _document.GetFileKey(*row).empty()) {
            for (size_t language = 0; language < _document.GetLanguages().size(); ++language) {
                if (_document.HasString(*row, language)) {
                    _table->Remove(_document.GetLanguages()[language], *running);
                }
            }
        }
        _document.DeleteKey(*row);
        OnEdited();
        ClearSelection();
    }

    void StringTablePanelModel::SetText(size_t row, size_t language, StringView text, Optional<UIPluralCategory> form) {
        if (const Optional<StringView> current = _document.GetText(row, language, form); current && *current == text) {
            return;
        }
        // The view may be of the cell's own text, which the document is about to replace
        const String value{text};
        _document.SetText(row, language, value, form);
        Preview(row, language);
        OnEdited();
    }

    void StringTablePanelModel::OnEdited() {
        _view.dirty = _document.IsDirty();
        _view.changedOnDisk = false;
        ++_revision;
    }

    void StringTablePanelModel::Select(StringView key) {
        if (!_document.FindRow(key)) {
            return;
        }
        _selected = String{key};
        _view.confirmDelete = false;
        RefreshSelection();
    }

    void StringTablePanelModel::ClearSelection() {
        _selected.clear();
        _view.hasSelection = false;
        _view.selectedKey.clear();
        _view.canMakePlural = false;
        FillPlaces(_view.references, _view.hasReferences, {});
    }

    void StringTablePanelModel::RefreshSelection() {
        const Optional<size_t> row = _selected.empty() ? std::nullopt : _document.FindRow(_selected);
        if (!row) {
            ClearSelection();
            return;
        }
        _view.hasSelection = true;
        _view.selectedKey = _selected;
        _view.canMakePlural = !_document.IsPlural(*row);
        const StringView fileKey = _document.GetFileKey(*row);
        FillPlaces(_view.references, _view.hasReferences, FindStringUses(*_files, fileKey.empty() ? StringView{_selected} : fileKey));
    }

    Optional<StringView> StringTablePanelModel::RunningKey(size_t row) const {
        const StringView fileKey = _document.GetFileKey(row);
        if (!fileKey.empty()) {
            return fileKey;
        }
        const StringView key = _document.GetKey(row);
        for (size_t other = 0; other < _document.GetRowCount(); ++other) {
            if (_document.GetFileKey(other) == key) {
                return std::nullopt;
            }
        }
        return key;
    }

    void StringTablePanelModel::Preview(size_t row, size_t language) {
        const Optional<StringView> key = RunningKey(row);
        const PoolString id = _document.GetLanguages()[language];
        if (!key || !PutInTable(*_table, _document, row, language, *key)) {
            return;
        }
        const bool listed = eastl::any_of(_tableStrings.begin(), _tableStrings.end(), [&](const auto& shown) { return shown.first == id && StringView{shown.second} == *key; });
        if (!listed) {
            _tableStrings.emplace_back(id, String{*key});
        }
    }

    void StringTablePanelModel::TakeFileStrings(const StringTableDocument& file, bool set) {
        _tableStrings.clear();
        for (size_t row = 0; row < file.GetRowCount(); ++row) {
            for (size_t language = 0; language < file.GetLanguages().size(); ++language) {
                if (!file.HasString(row, language)) {
                    continue;
                }
                if (set) {
                    (void)PutInTable(*_table, file, row, language, file.GetKey(row));
                }
                _tableStrings.emplace_back(file.GetLanguages()[language], String{file.GetKey(row)});
            }
        }
    }

    void StringTablePanelModel::ShowInTable(const StringTableDocument& file) {
        for (const auto& [language, key] : _tableStrings) {
            _table->Remove(language, key);
        }
        TakeFileStrings(file, true);
    }

    void StringTablePanelModel::ShowTextInTable(StringView fileText) {
        StringTableDocument file;
        String error;
        if (file.Load(fileText, error)) {
            ShowInTable(file);
        }
    }

    void StringTablePanelModel::SendHighlight(bool on) {
        if (on != _highlightSent) {
            _highlightSent = on;
            ViewportTextFitHighlightEvent::Emit(on);
        }
    }

    void StringTablePanelModel::SyncLanguage() {
        const Vector<PoolString>& ids = _table->GetLanguages();
        if (ids != _languageIds) {
            _languageIds = ids;
            _view.languages.clear();
            for (const PoolString id : ids) {
                _view.languages.emplace_back(id.ToStringView());
            }
        } else if (_view.languageIndex != _shownLanguageIndex && _view.languageIndex >= 0 && static_cast<size_t>(_view.languageIndex) < ids.size()) {
            const PoolString before = _table->GetLanguage();
            const PoolString chosen = ids[static_cast<size_t>(_view.languageIndex)];
            if (_table->SetLanguage(chosen)) {
                if (!_languageBefore) {
                    _languageBefore = before;
                }
                _languageChosen = chosen;
            }
        }
        const auto current = eastl::find(_languageIds.begin(), _languageIds.end(), _table->GetLanguage());
        _shownLanguageIndex = current != _languageIds.end() ? static_cast<int32_t>(current - _languageIds.begin()) : 0;
        _view.languageIndex = _shownLanguageIndex;
    }

    void StringTablePanelModel::RebuildRowsIfStale() {
        if (_shownRevision == _revision && _view.search == _shownSearch && _view.onlyMissing == _shownOnlyMissing && _view.onlyDiffering == _shownOnlyDiffering) {
            return;
        }
        _shownRevision = _revision;
        _shownSearch = _view.search;
        _shownOnlyMissing = _view.onlyMissing;
        _shownOnlyDiffering = _view.onlyDiffering;
        _shownRows.clear();
        for (size_t row = 0; row < _document.GetRowCount(); ++row) {
            StringTableShownRow shown{row, std::nullopt, _document.IsMissing(row), _document.PlaceholdersDiffer(row)};
            if ((_shownOnlyMissing && !shown.missing) || (_shownOnlyDiffering && !shown.differs) || !_document.Matches(row, _shownSearch)) {
                continue;
            }
            if (!_document.IsPlural(row)) {
                _shownRows.push_back(shown);
                continue;
            }
            const UIPlural::Categories forms = _document.GetRowForms(row);
            for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                if ((forms & UIPlural::Bit(category)) != 0) {
                    shown.form = category;
                    _shownRows.push_back(shown);
                }
            }
        }
    }

    void StringTablePanelModel::AppendDocuments(Vector<EditorDocumentState>& out) const {
        // A cell still being typed in is unsaved work too: a way out of the editor has to see it, and the saver writes it
        if ((_document.IsDirty() || _slot.HasPendingChange()) && !_saving) {
            out.push_back(MakeConfigDocument(*_configs, EditorDocumentKind::Config, PoolString(Names::config).ToStringView(), true, Names::config));
        }
    }

}  // namespace BECore
