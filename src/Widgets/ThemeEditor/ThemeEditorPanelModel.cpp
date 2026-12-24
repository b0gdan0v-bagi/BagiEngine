#include "ThemeEditorPanelModel.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIContrast.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>
#include <Generated/ThemeEditorPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto config = "UIThemes"_intern;
        };

        constexpr StringView kThemeFile = "config/UIThemes.xml";
        constexpr const char* kPass = "Pass";
        constexpr const char* kFail = "Fail";

        template <typename TItem>
        bool Contains(const Vector<TItem>& items, const TItem& item) {
            return eastl::find(items.begin(), items.end(), item) != items.end();
        }

    }  // namespace

    ThemeEditorPanelModel::~ThemeEditorPanelModel() {
        if (_table == nullptr) {
            return;
        }
        // The theme first: a theme the panel made may be the current one
        RestoreTheme();
        if (!_touched.empty() || !_createdThemes.empty()) {
            ShowTextInTable(_loadedText);
        }
    }

    void ThemeEditorPanelModel::SetServices(ConfigManager& configs, const FileSystem& files, UIThemes& table) {
        _configs = &configs;
        _files = &files;
        _table = &table;
    }

    void ThemeEditorPanelModel::Initialize() {
        if (_table == nullptr) {
            SetServices(CoreManager::GetConfigManager(), CoreManager::GetFileSystem(), CoreManager::GetUIThemes());
        }
        Subscribe<ConfigEvents::ConfigChangedEvent, &ThemeEditorPanelModel::OnConfigChanged>(this);
        // The running table was loaded by the game, which may have set colours of its own since: nothing is put there
        Load(Show::Nothing);
        _documents = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendDocuments(out); }, [this](StringView) { Save(); });
        _slot.Register();
    }

    TypedRef ThemeEditorPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ThemeEditorPanelModel::Update() {
        SyncTheme();
        RebuildRowsIfStale();
        _view.canSave = _view.dirty;
    }

    bool ThemeEditorPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kThemeEditorSave)) {
            Save();
        } else if (is(EditorCommandIds::kThemeEditorRevert)) {
            Revert();
        } else if (is(EditorCommandIds::kThemeEditorDuplicate)) {
            Duplicate();
        } else if (is(EditorCommandIds::kThemeEditorSetColor)) {
            SetColorFromArgument(argument);
        } else {
            return false;
        }
        Update();
        return true;
    }

    void ThemeEditorPanelModel::OnOpenChanged(bool open) {
        _open = open;
        if (open && !_document.IsDirty() && HasFileMoved()) {
            Load(Show::WholeFile);
        }
    }

    void ThemeEditorPanelModel::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        // An edit of the cached document that is not on disk yet is no change of the file
        if (event.name != Names::config || _saving || !HasFileMoved()) {
            return;
        }
        Load(Show::WholeFile);
        _view.changedOnDisk = true;
    }

    String ThemeEditorPanelModel::ReadFileText(String& text) const {
        if (!_configs->HasConfig(Names::config)) {
            const Path file = _files->ResolvePath(kThemeFile);
            if (file.Empty()) {
                return "There is no {}: this app has no themes"_format(kThemeFile);
            }
            // The config manager did not take it: the file's own fault is told when it has one
            ThemeDocument probe;
            String error;
            if (const std::expected<String, String> read = ReadTextFile(file.View()); read && !probe.Load(*read, error)) {
                return "{}: {}"_format(kThemeFile, error);
            }
            return "{} is not a loaded config: restart the editor to read it"_format(kThemeFile);
        }
        if (_configs->IsBinaryConfig(Names::config)) {
            return String{"The theme file is cooked (.bin): it is edited in the XML sources"};
        }
        std::expected<String, String> read = ReadTextFile(_configs->GetConfigFilePath(Names::config).View());
        if (!read) {
            return "{}: {}"_format(kThemeFile, read.error());
        }
        text = eastl::move(*read);
        return String{};
    }

    bool ThemeEditorPanelModel::HasFileMoved() const {
        String text;
        return !ReadFileText(text).empty() || !_view.loaded || text != _loadedText;
    }

    void ThemeEditorPanelModel::Load(Show show) {
        const String previous = eastl::move(_loadedText);
        _loadedText.clear();
        String text;
        String error = ReadFileText(text);
        _view.loaded = error.empty() && _document.Load(text, error);
        if (_view.loaded) {
            _view.message.clear();
            _loadedText = eastl::move(text);
            if (show != Show::Nothing) {
                ShowInTable(_document, show == Show::WholeFile);
            }
        } else {
            _view.message = eastl::move(error);
            // A text that is no theme file leaves the document empty
            String ignored;
            _document.Load({}, ignored);
            if (show != Show::Nothing) {
                ShowTextInTable(previous);
            }
        }
        _view.dirty = false;
        _view.changedOnDisk = false;
        ++_revision;
    }

    void ThemeEditorPanelModel::Save() {
        if (!_view.loaded || !_document.IsDirty()) {
            return;
        }
        // The text is patched from the bytes that were read: writing it over other bytes would lose their change
        if (HasFileMoved()) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {} changed on disk since it was read, Revert reads it again"_format(kThemeFile));
            return;
        }
        String text;
        String error;
        if (!_document.BuildText(text, error)) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {}"_format(error));
            return;
        }
        // Asked before the write, whose event the other panels answer. This panel's own row is left out meanwhile (`_saving`):
        // the first row of a file wins, and it would hide another editor's
        _saving = true;
        const Vector<EditorDocumentState> documents = CoreManager::GetEditorDocuments().Collect();
        const bool held = eastl::any_of(documents.begin(), documents.end(), [](const EditorDocumentState& document) { return document.dirty && StringView{document.path} == kThemeFile; });
        // The write would make that editor drop its edits of the file
        if (held) {
            _saving = false;
            EditorToastEvent::Emit(
                ToastLevel::Error,
                "Not saved: {} has unsaved edits in the Config Editor or of a control client. Discard them there: saving them there drops the edits of this panel"_format(kThemeFile));
            return;
        }
        const bool saved = _configs->SaveConfigText(Names::config, text);
        _saving = false;
        if (!saved) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {} was not written, the log says why"_format(kThemeFile));
            return;
        }
        Load(Show::Touched);
    }

    void ThemeEditorPanelModel::Revert() {
        RestoreTheme();
        Load(Show::Touched);
    }

    void ThemeEditorPanelModel::Duplicate() {
        if (!_view.loaded) {
            return;
        }
        String error;
        if (!_document.DuplicateTheme(_shown, _view.newThemeName, error)) {
            EditorToastEvent::Emit(ToastLevel::Error, eastl::move(error));
            return;
        }
        const PoolString copy = _document.GetThemes().back();
        for (const PoolString token : _document.GetTokens(copy)) {
            SetInTable(copy, token.ToStringView(), *_document.GetOwnColor(copy, token.ToStringView()));
        }
        _view.newThemeName.clear();
        ChooseTheme(copy);
        OnEdited();
    }

    void ThemeEditorPanelModel::SetColorFromArgument(StringView argument) {
        const size_t space = argument.find(' ');
        const auto color = space == StringView::npos ? std::nullopt : UIText::ParseColor(argument.substr(space + 1));
        if (!color) {
            EditorToastEvent::Emit(ToastLevel::Error, "Theme Editor: the argument is a token and a colour, like 'panel #223344'");
            return;
        }
        if (!SetColor(argument.substr(0, space), *color)) {
            EditorToastEvent::Emit(ToastLevel::Error, "Theme Editor: there is no token '{}' in this file"_format(argument.substr(0, space)));
        }
    }

    bool ThemeEditorPanelModel::SetColor(StringView token, const Color& color) {
        if (!_view.loaded || !_document.SetColor(_shown, token, color)) {
            return false;
        }
        SetInTable(_shown, token, color);
        OnEdited();
        return true;
    }

    void ThemeEditorPanelModel::OnEdited() {
        _view.dirty = _document.IsDirty();
        _view.changedOnDisk = false;
        ++_revision;
    }

    void ThemeEditorPanelModel::SetInTable(PoolString theme, StringView token, const Color& color) {
        if (!_table->HasTheme(theme) && !Contains(_createdThemes, theme)) {
            _createdThemes.push_back(theme);
        }
        if (!_table->Set(theme, token, color)) {
            return;
        }
        const Pair<PoolString, PoolString> entry{theme, PoolString::Intern(token)};
        if (!Contains(_touched, entry)) {
            _touched.push_back(entry);
        }
    }

    void ThemeEditorPanelModel::ShowInTable(const ThemeDocument& file, bool wholeFile) {
        if (wholeFile) {
            for (const PoolString theme : file.GetThemes()) {
                for (const PoolString token : file.GetTokens(theme)) {
                    _table->Set(theme, token.ToStringView(), *file.GetOwnColor(theme, token.ToStringView()));
                }
            }
        }
        for (const auto& [theme, token] : _touched) {
            if (const Optional<Color> own = file.GetOwnColor(theme, token.ToStringView())) {
                _table->Set(theme, token.ToStringView(), *own);
            } else {
                _table->Remove(theme, token.ToStringView());
            }
        }
        _touched.clear();
        // A theme the file has now (the panel's own, saved) stays
        for (const PoolString theme : _createdThemes) {
            if (!Contains(file.GetThemes(), theme)) {
                _table->RemoveTheme(theme);
            }
        }
        _createdThemes.clear();
    }

    void ThemeEditorPanelModel::ShowTextInTable(StringView fileText) {
        ThemeDocument file;
        String error;
        if (!file.Load(fileText, error)) {
            // No file: what the panel put there has no colours to go back to
            String ignored;
            file.Load({}, ignored);
        }
        ShowInTable(file, false);
    }

    void ThemeEditorPanelModel::ChooseTheme(PoolString theme) {
        const PoolString before = _table->GetTheme();
        if (_table->SetTheme(theme)) {
            if (!_themeBefore) {
                _themeBefore = before;
            }
            _themeChosen = theme;
        }
        _shown = theme;
        _seenTheme = _table->GetTheme();
    }

    void ThemeEditorPanelModel::RestoreTheme() {
        // A theme the game chose since is the game's
        if (_themeBefore && _table->GetTheme() == _themeChosen) {
            _table->SetTheme(*_themeBefore);
        }
        _themeBefore.reset();
        _themeChosen = PoolString{};
    }

    void ThemeEditorPanelModel::SyncTheme() {
        const Vector<PoolString>& ids = _document.GetThemes();
        const bool listChanged = ids != _themeIds;
        if (listChanged) {
            _themeIds = ids;
            _view.themes.clear();
            for (const PoolString id : ids) {
                _view.themes.emplace_back(id.ToStringView());
            }
        }
        const bool picked = _view.themeIndex != _shownIndex && _view.themeIndex >= 0 && static_cast<size_t>(_view.themeIndex) < ids.size();
        const PoolString current = _table->GetTheme();
        if (picked) {
            ChooseTheme(ids[static_cast<size_t>(_view.themeIndex)]);
        } else if (current != _seenTheme || listChanged) {
            // The game's own switch is followed, and a theme that is gone is left for the current one
            _seenTheme = current;
            if (Contains(ids, current)) {
                _shown = current;
            }
        }
        if (!Contains(ids, _shown)) {
            _shown = ids.empty() ? PoolString{} : ids.front();
        }
        const auto shown = eastl::find(ids.begin(), ids.end(), _shown);
        _shownIndex = shown != ids.end() ? static_cast<int32_t>(shown - ids.begin()) : 0;
        _view.themeIndex = _shownIndex;
    }

    void ThemeEditorPanelModel::RebuildRowsIfStale() {
        if (_rowsRevision == _revision && _rowsTheme == _shown) {
            return;
        }
        _rowsRevision = _revision;
        _rowsTheme = _shown;
        _view.pairs.clear();
        _view.failingCount = 0;
        for (const UIContrastPair& pair : _document.GetPairs()) {
            ThemeEditorPairRow& row = _view.pairs.emplace_back();
            row.text = String{pair.text.ToStringView()};
            row.on = String{pair.on.ToStringView()};
            row.min = "{}"_format(pair.minRatio);
            const Optional<Color> text = _document.GetColor(_shown, pair.text.ToStringView());
            const Optional<Color> plate = _document.GetColor(_shown, pair.on.ToStringView());
            if (!text || !plate) {
                row.passes = false;
                row.result = "No colour: {}"_format(text ? pair.on.ToStringView() : pair.text.ToStringView());
                continue;
            }
            const float ratio = WcagContrastRatio(*text, *plate);
            row.ratio = "{:.2f}"_format(ratio);
            row.passes = ratio >= pair.minRatio;
            row.result = row.passes ? kPass : kFail;
            _view.failingCount += row.passes ? 0 : 1;
        }
        _view.hasPairs = !_view.pairs.empty();
    }

    void ThemeEditorPanelModel::AppendDocuments(Vector<EditorDocumentState>& out) const {
        if (_document.IsDirty() && !_saving) {
            out.push_back(MakeConfigDocument(*_configs, EditorDocumentKind::Config, PoolString(Names::config).ToStringView(), true, Names::config));
        }
    }

}  // namespace BECore
