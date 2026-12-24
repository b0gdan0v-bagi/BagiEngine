#include "StringTableDocument.h"

#include <BECore/Config/XmlTextPatch.h>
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

    const StringTableDocument::FileString& StringTableDocument::Shown(const Cell& cell) {
        for (const FileString& copy : cell.copies) {
            if (copy.element.attribute(kTextAttribute)) {
                return copy;
            }
        }
        return cell.copies.front();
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
                FileString copy{entry, path, {}};
                StagedChanges::AppendChildPath(copy.textKey, kStringElement, index);
                copy.keyKey = copy.textKey;
                StagedChanges::AppendAttributeKey(copy.textKey, kTextAttribute);
                StagedChanges::AppendAttributeKey(copy.keyKey, kKeyAttribute);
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

    Optional<StringView> StringTableDocument::GetText(size_t row, size_t language) const {
        const Cell& cell = _rows[row].cells[language];
        if (cell.copies.empty()) {
            return cell.added ? Optional<StringView>(StringView{*cell.added}) : std::nullopt;
        }
        const FileString& shown = Shown(cell);
        if (const String* staged = _staged.Get(shown.textKey)) {
            return StringView{*staged};
        }
        const pugi::xml_attribute text = shown.element.attribute(kTextAttribute);
        return text ? Optional<StringView>(StringView{text.value()}) : std::nullopt;
    }

    void StringTableDocument::SetText(size_t row, size_t language, StringView text) {
        Cell& cell = _rows[row].cells[language];
        if (cell.copies.empty()) {
            if (!cell.added) {
                ++_addedCount;
            }
            cell.added = String{text};
            return;
        }
        const FileString& shown = Shown(cell);
        const pugi::xml_attribute attribute = shown.element.attribute(kTextAttribute);
        if (attribute && text == StringView{attribute.value()}) {
            _staged.Remove(shown.textKey);
        } else {
            _staged.Set(shown.textKey, attribute, text);
        }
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
                _staged.Remove(copy.textKey);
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
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            if (!GetText(row, language)) {
                return true;
            }
        }
        return false;
    }

    bool StringTableDocument::PlaceholdersDiffer(size_t row) const {
        Optional<Vector<StringView>> first;
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            const auto text = GetText(row, language);
            if (!text) {
                continue;
            }
            Vector<StringView> names = Placeholders(*text);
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
        for (size_t language = 0; language < _languageIds.size(); ++language) {
            const auto text = GetText(row, language);
            if (text && ContainsIgnoringAsciiCase(*text, search)) {
                return true;
            }
        }
        return false;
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
                    if (const String* text = _staged.Get(copy.textKey)) {
                        attributes.push_back({kTextAttribute, *text});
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
                    after = Shown(cell).element;
                    inRun = false;
                } else if (cell.added) {
                    if (!inRun) {
                        insertions.push_back({after ? after.parent() : _languageElements[language].front().first, after, {}});
                        inRun = true;
                    }
                    insertions.back().elements.push_back({kStringElement, {{kKeyAttribute, row.key}, {kTextAttribute, *cell.added}}});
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
