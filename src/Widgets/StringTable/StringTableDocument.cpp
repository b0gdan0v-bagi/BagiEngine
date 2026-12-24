#include "StringTableDocument.h"

#include <BECore/Config/XmlTextPatch.h>
#include <BECore/UI/UIStringGaps.h>
#include <BECore/UI/UIStrings.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr const char* kRootElement = "UIStrings";
        constexpr const char* kLanguageElement = "language";
        constexpr const char* kStringElement = "string";
        constexpr const char* kDefaultAttribute = "default";
        constexpr const char* kIdAttribute = "id";
        constexpr const char* kKeyAttribute = "key";
        constexpr const char* kTextAttribute = "text";

        constexpr StringView kKeyPunctuation = "_.-";

        /// A key that every file can name as it is, with nothing to escape
        bool IsPlainKey(StringView key) {
            return !key.empty() && eastl::all_of(key.begin(), key.end(),
                                                 [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || kKeyPunctuation.find(c) != StringView::npos; });
        }

        /// The set of `{name}` of @p text by the grammar of `UIVars::Expand`: `{{` is a literal brace, an unclosed `{` text
        Vector<StringView> Placeholders(StringView text) {
            Vector<StringView> names;
            for (size_t open = text.find('{'); open != StringView::npos; open = text.find('{', open)) {
                if (open + 1 < text.size() && text[open + 1] == '{') {
                    open += 2;
                    continue;
                }
                const size_t close = text.find('}', open + 1);
                if (close == StringView::npos) {
                    break;
                }
                names.push_back(text.substr(open + 1, close - open - 1));
                open = close + 1;
            }
            eastl::sort(names.begin(), names.end());
            names.erase(eastl::unique(names.begin(), names.end()), names.end());
            return names;
        }

        bool ContainsIgnoringAsciiCase(StringView text, StringView part) {
            const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
            return part.empty() || eastl::search(text.begin(), text.end(), part.begin(), part.end(), [&lower](char a, char b) { return lower(a) == lower(b); }) != text.end();
        }

    }  // namespace

    const char* StringTableDocument::AttributeName(size_t index) {
        // The names of the forms are literals, so their views end in a NUL
        return index == kTextIndex ? kTextAttribute : UIPlural::GetName(static_cast<UIPluralCategory>(index - 1)).data();
    }

    size_t StringTableDocument::ShownIndex(const Cell& cell) {
        for (size_t i = 0; i < cell.copies.size(); ++i) {
            for (size_t index = 0; index < kValueCount; ++index) {
                if (cell.copies[i].element.attribute(AttributeName(index))) {
                    return i;
                }
            }
        }
        return 0;
    }

    Optional<StringView> StringTableDocument::Read(const Cell& cell, size_t index) const {
        if (cell.copies.empty()) {
            if (!cell.added || !(*cell.added)[index]) {
                return std::nullopt;
            }
            return StringView{*(*cell.added)[index]};
        }
        const FileString& shown = cell.copies[ShownIndex(cell)];
        if (const String* staged = _staged.Get(shown.valueKeys[index])) {
            return StringView{*staged};
        }
        if (index == kTextIndex && shown.textMoved) {
            return std::nullopt;
        }
        const pugi::xml_attribute held = shown.element.attribute(AttributeName(index));
        return held ? Optional<StringView>(StringView{held.value()}) : std::nullopt;
    }

    UIPlural::Categories StringTableDocument::FormsOf(const Cell& cell) const {
        UIPlural::Categories forms = 0;
        for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
            if (Read(cell, FormIndex(category))) {
                forms |= UIPlural::Bit(category);
            }
        }
        return forms;
    }

    bool StringTableDocument::AnyText(const Cell& cell, FunctionRef<bool(StringView)> visit) const {
        const bool plain = FormsOf(cell) == 0;
        for (size_t index = plain ? kTextIndex : kTextIndex + 1; index < (plain ? kTextIndex + 1 : kValueCount); ++index) {
            if (const Optional<StringView> text = Read(cell, index); text && visit(*text)) {
                return true;
            }
        }
        return false;
    }

    void StringTableDocument::Write(Cell& cell, size_t index, StringView value) {
        if (cell.copies.empty()) {
            if (!cell.added) {
                cell.added.emplace();
                ++_addedCount;
            }
            (*cell.added)[index] = String{value};
            return;
        }
        const FileString& shown = cell.copies[ShownIndex(cell)];
        const pugi::xml_attribute held = shown.element.attribute(AttributeName(index));
        if (held && value == StringView{held.value()}) {
            _staged.Remove(shown.valueKeys[index]);
        } else {
            _staged.Set(shown.valueKeys[index], held, value);
        }
    }

    void StringTableDocument::MoveTextToOther(Cell& cell) {
        const String text{Read(cell, kTextIndex).value_or(StringView{})};
        Write(cell, FormIndex(UIPluralCategory::Other), text);
        if (cell.copies.empty()) {
            (*cell.added)[kTextIndex].reset();
            return;
        }
        FileString& shown = cell.copies[ShownIndex(cell)];
        _staged.Remove(shown.valueKeys[kTextIndex]);
        shown.textMoved = true;
    }

    void StringTableDocument::Reset() {
        _staged.Clear();
        _removed.clear();
        _rows.clear();
        _languageIds.clear();
        _languageElements.clear();
        _defaultLanguage = 0;
        _addedCount = 0;
        _document.reset();
        _text.clear();
    }

    bool StringTableDocument::Load(StringView text, String& error) {
        Reset();
        if (!XmlTextPatch::Parse(text, _document, error)) {
            _document.reset();
            return false;
        }
        const pugi::xml_node root = _document.document_element();
        if (StringView{root.name()} != kRootElement) {
            error = Format("the root element is '{}', not '{}'", root.name(), kRootElement);
            _document.reset();
            return false;
        }
        _text.assign(text.data(), text.size());

        size_t child = 0;
        for (const pugi::xml_node element : root.children()) {
            if (element.type() != pugi::node_element) {
                continue;
            }
            const size_t index = child++;
            const StringView id = element.attribute(kIdAttribute).value();
            if (StringView{element.name()} != kLanguageElement || id.empty()) {
                continue;
            }
            const PoolString language = PoolString::Intern(id);
            const size_t found = static_cast<size_t>(eastl::find(_languageIds.begin(), _languageIds.end(), language) - _languageIds.begin());
            if (found == _languageIds.size()) {
                _languageIds.push_back(language);
                _languageElements.emplace_back();
            }
            String path = kRootElement;
            StagedChanges::AppendChildPath(path, kLanguageElement, index);
            _languageElements[found].emplace_back(element, eastl::move(path));
        }

        const StringView defaultId = root.attribute(kDefaultAttribute).value();
        for (size_t i = 0; i < _languageIds.size(); ++i) {
            if (_languageIds[i].ToStringView() == defaultId) {
                _defaultLanguage = i;
            }
        }

        // The default language first: its order is the order of the table
        HashMap<String, size_t> rowsByKey;
        if (!_languageIds.empty()) {
            ReadLanguage(_defaultLanguage, rowsByKey);
        }
        for (size_t i = 0; i < _languageIds.size(); ++i) {
            if (i != _defaultLanguage) {
                ReadLanguage(i, rowsByKey);
            }
        }
        return true;
    }

    void StringTableDocument::ReadLanguage(size_t language, HashMap<String, size_t>& rowsByKey) {
        for (const auto& [element, path] : _languageElements[language]) {
            size_t child = 0;
            for (const pugi::xml_node entry : element.children()) {
                if (entry.type() != pugi::node_element) {
                    continue;
                }
                const size_t index = child++;
                const StringView key = entry.attribute(kKeyAttribute).value();
                // What UIStrings refuses is no key of the table and stays in the file as it is
                if (StringView{entry.name()} != kStringElement || !UIStrings::IsValidKey(key)) {
                    continue;
                }
                const auto [found, isNew] = rowsByKey.emplace(String{key}, _rows.size());
                if (isNew) {
                    _rows.push_back(Row{String{key}, String{key}, Vector<Cell>(_languageIds.size())});
                }
                String elementPath = path;
                StagedChanges::AppendChildPath(elementPath, kStringElement, index);
                FileString copy{entry, {}, elementPath};
                StagedChanges::AppendAttributeKey(copy.keyKey, kKeyAttribute);
                for (size_t value = 0; value < kValueCount; ++value) {
                    copy.valueKeys[value] = elementPath;
                    StagedChanges::AppendAttributeKey(copy.valueKeys[value], AttributeName(value));
                }
                _rows[found->second].cells[language].copies.push_back(eastl::move(copy));
            }
        }
    }

    StringView StringTableDocument::GetKey(size_t row) const {
        return _rows[row].key;
    }

    StringView StringTableDocument::GetFileKey(size_t row) const {
        return _rows[row].fileKey;
    }

    Optional<size_t> StringTableDocument::FindRow(StringView key) const {
        for (size_t i = 0; i < _rows.size(); ++i) {
            if (StringView{_rows[i].key} == key) {
                return i;
            }
        }
        return std::nullopt;
    }

    Optional<StringView> StringTableDocument::GetText(size_t row, size_t language, Optional<UIPluralCategory> form) const {
        const Cell& cell = _rows[row].cells[language];
        if (FormsOf(cell) != 0) {
            return form ? Read(cell, FormIndex(*form)) : std::nullopt;
        }
        return !form || *form == UIPluralCategory::Other ? Read(cell, kTextIndex) : std::nullopt;
    }

    void StringTableDocument::SetText(size_t row, size_t language, StringView text, Optional<UIPluralCategory> form) {
        Cell& cell = _rows[row].cells[language];
        if (!form && !IsPlural(row)) {
            Write(cell, kTextIndex, text);
            return;
        }
        const UIPluralCategory category = form.value_or(UIPluralCategory::Other);
        if (FormsOf(cell) == 0) {
            const bool plain = Read(cell, kTextIndex).has_value();
            if (category == UIPluralCategory::Other && (plain || !UIPlural::FindRule(_languageIds[language].ToStringView()))) {
                Write(cell, kTextIndex, text);
                return;
            }
            if (plain) {
                MoveTextToOther(cell);
            }
        }
        Write(cell, FormIndex(category), text);
    }

    bool StringTableDocument::HasString(size_t row, size_t language) const {
        const Cell& cell = _rows[row].cells[language];
        return Read(cell, kTextIndex).has_value() || FormsOf(cell) != 0;
    }

    bool StringTableDocument::IsPlural(size_t row) const {
        return eastl::any_of(_rows[row].cells.begin(), _rows[row].cells.end(), [this](const Cell& cell) { return FormsOf(cell) != 0; });
    }

    UIPlural::Categories StringTableDocument::GetForms(size_t row, size_t language) const {
        return FormsOf(_rows[row].cells[language]);
    }

    UIPlural::Categories StringTableDocument::GetCellForms(size_t row, size_t language) const {
        const Optional<UIPluralRule> rule = UIPlural::FindRule(_languageIds[language].ToStringView());
        const UIPlural::Categories asked = rule ? UIPlural::GetCategories(*rule) : UIPlural::Bit(UIPluralCategory::Other);
        return static_cast<UIPlural::Categories>(asked | GetForms(row, language));
    }

    UIPlural::Categories StringTableDocument::GetRowForms(size_t row) const {
        UIPlural::Categories forms = 0;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            forms |= GetCellForms(row, language);
        }
        return forms;
    }

    bool StringTableDocument::MakePlural(size_t row, String& error) {
        if (IsPlural(row)) {
            error = Format("the key '{}' is plural already", GetKey(row));
            return false;
        }
        Vector<bool> ruled;
        Optional<size_t> first;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            ruled.push_back(UIPlural::FindRule(_languageIds[language].ToStringView()).has_value());
            if (ruled.back() && (!first || language == _defaultLanguage)) {
                first = language;
            }
        }
        if (!first) {
            error = "the plural rules of no language of the table are known";
            return false;
        }
        bool moved = false;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            Cell& cell = _rows[row].cells[language];
            if (ruled[language] && Read(cell, kTextIndex)) {
                MoveTextToOther(cell);
                moved = true;
            }
        }
        if (!moved) {
            Write(_rows[row].cells[*first], FormIndex(UIPluralCategory::Other), {});
        }
        return true;
    }

    bool StringTableDocument::CheckNewKey(StringView key, bool anyCharacters, String& error) const {
        if (!anyCharacters && !IsPlainKey(key)) {
            error = Format("'{}' is not a key: use letters, digits, '_', '.' and '-'", key);
            return false;
        }
        if (FindRow(key)) {
            error = Format("the key '{}' is in the table", key);
            return false;
        }
        return true;
    }

    bool StringTableDocument::AddKey(StringView key, String& error) {
        if (_languageIds.empty()) {
            error = "the file has no language";
            return false;
        }
        if (!CheckNewKey(key, false, error)) {
            return false;
        }
        _rows.push_back(Row{String{key}, String{}, Vector<Cell>(_languageIds.size())});
        SetText(_rows.size() - 1, _defaultLanguage, {});
        return true;
    }

    bool StringTableDocument::RenameKey(size_t row, StringView key, String& error) {
        Row& renamed = _rows[row];
        if (key == StringView{renamed.key}) {
            return true;
        }
        const bool takenBack = !renamed.fileKey.empty() && key == StringView{renamed.fileKey};
        if (!CheckNewKey(key, takenBack, error)) {
            return false;
        }
        renamed.key = String{key};
        for (const Cell& cell : renamed.cells) {
            for (const FileString& copy : cell.copies) {
                if (takenBack) {
                    _staged.Remove(copy.keyKey);
                } else {
                    _staged.Set(copy.keyKey, copy.element.attribute(kKeyAttribute), key);
                }
            }
        }
        return true;
    }

    void StringTableDocument::DeleteKey(size_t row) {
        for (const Cell& cell : _rows[row].cells) {
            for (const FileString& copy : cell.copies) {
                for (const String& valueKey : copy.valueKeys) {
                    _staged.Remove(valueKey);
                }
                _staged.Remove(copy.keyKey);
                _removed.push_back(copy.element);
            }
            if (cell.added) {
                --_addedCount;
            }
        }
        _rows.erase(_rows.begin() + row);
    }

    bool StringTableDocument::IsDirty() const {
        return !_staged.IsEmpty() || !_removed.empty() || _addedCount != 0;
    }

    Vector<StringTableDocument::Rename> StringTableDocument::GetRenames() const {
        Vector<Rename> renames;
        for (const Row& row : _rows) {
            if (!row.fileKey.empty() && row.key != row.fileKey) {
                renames.push_back({row.fileKey, row.key});
            }
        }
        return renames;
    }

    bool StringTableDocument::IsMissing(size_t row) const {
        if (!IsPlural(row)) {
            for (size_t language = 0; language < _languageIds.size(); ++language) {
                if (!GetText(row, language)) {
                    return true;
                }
            }
            return false;
        }
        Vector<StringView> languages;
        Vector<UIStringGapSource> strings;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            const Cell& cell = _rows[row].cells[language];
            languages.push_back(_languageIds[language].ToStringView());
            strings.push_back({language, GetKey(row), Read(cell, kTextIndex).has_value(), FormsOf(cell)});
        }
        const Vector<UIStringGap> gaps = FindUIStringGaps(languages, strings);
        // Unknown rules are a fault of the language, not of the key
        return eastl::any_of(gaps.begin(), gaps.end(), [](const UIStringGap& gap) { return gap.kind != UIStringGapKind::UnknownRules; });
    }

    bool StringTableDocument::PlaceholdersDiffer(size_t row) const {
        Optional<Vector<StringView>> first;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            if (!HasString(row, language)) {
                continue;
            }
            Vector<StringView> names;
            (void)AnyText(_rows[row].cells[language], [&names](StringView text) {
                const Vector<StringView> found = Placeholders(text);
                names.insert(names.end(), found.begin(), found.end());
                return false;
            });
            eastl::sort(names.begin(), names.end());
            names.erase(eastl::unique(names.begin(), names.end()), names.end());
            if (!first) {
                first = eastl::move(names);
            } else if (*first != names) {
                return true;
            }
        }
        return false;
    }

    bool StringTableDocument::Matches(size_t row, StringView search) const {
        if (ContainsIgnoringAsciiCase(_rows[row].key, search)) {
            return true;
        }
        return eastl::any_of(_rows[row].cells.begin(), _rows[row].cells.end(),
                             [&](const Cell& cell) { return AnyText(cell, [search](StringView text) { return ContainsIgnoringAsciiCase(text, search); }); });
    }

    bool StringTableDocument::BuildText(String& out, String& error) const {
        Vector<XmlTextPatch::ElementEdit> edits;
        for (const Row& row : _rows) {
            for (const Cell& cell : row.cells) {
                for (const FileString& copy : cell.copies) {
                    Vector<XmlTextPatch::AttributeEdit> attributes;
                    if (const String* key = _staged.Get(copy.keyKey)) {
                        attributes.push_back({kKeyAttribute, *key});
                    }
                    if (copy.textMoved) {
                        attributes.push_back({kTextAttribute, std::nullopt});
                    }
                    for (size_t value = 0; value < kValueCount; ++value) {
                        if (const String* staged = _staged.Get(copy.valueKeys[value])) {
                            attributes.push_back({AttributeName(value), *staged});
                        }
                    }
                    if (!attributes.empty()) {
                        edits.push_back({copy.element, eastl::move(attributes)});
                    }
                }
            }
        }

        // A new element goes after the nearest key above it that its language has, so a run of new ones is one insertion
        Vector<XmlTextPatch::Insertion> insertions;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            pugi::xml_node after;
            bool inRun = false;
            for (const Row& row : _rows) {
                const Cell& cell = row.cells[language];
                if (!cell.copies.empty()) {
                    after = cell.copies[ShownIndex(cell)].element;
                    inRun = false;
                } else if (cell.added) {
                    if (!inRun) {
                        insertions.push_back({after ? after.parent() : _languageElements[language].front().first, after, {}});
                        inRun = true;
                    }
                    XmlTextPatch::NewElement element{kStringElement, {{kKeyAttribute, row.key}}};
                    for (size_t value = 0; value < kValueCount; ++value) {
                        if ((*cell.added)[value]) {
                            element.attributes.push_back({AttributeName(value), *(*cell.added)[value]});
                        }
                    }
                    insertions.back().elements.push_back(eastl::move(element));
                }
            }
        }

        String result;
        if (!XmlTextPatch::Apply(_text, edits, _removed, insertions, result, error)) {
            return false;
        }
        // The result replaces a person's file: it is not given out unless it reads back
        pugi::xml_document check;
        if (!XmlTextPatch::Parse(result, check, error)) {
            return false;
        }
        out = eastl::move(result);
        return true;
    }

}  // namespace BECore
