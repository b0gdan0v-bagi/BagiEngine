#include "ThemeDocument.h"

#include <BECore/Config/XmlTextPatch.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIValueText.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr const char* kRootElement = "UIThemes";
        constexpr const char* kThemeElement = "theme";
        constexpr const char* kColorElement = "color";
        constexpr const char* kDefaultAttribute = "default";
        constexpr const char* kIdAttribute = "id";
        constexpr const char* kNameAttribute = "name";
        constexpr const char* kValueAttribute = "value";

        constexpr StringView kIdPunctuation = "_.-";
        constexpr unsigned char kOpaque = 255;

        /// An id that every file can name as it is, with nothing to escape
        bool IsPlainId(StringView id) {
            return !id.empty() &&
                   eastl::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || kIdPunctuation.find(c) != StringView::npos; });
        }

        /// @p color in the form of @p oldText: `#rrggbb` stays hex (`#rrggbbaa` when the alpha needs it, in the case of its digits), anything else is `r,g,b,a`
        String FormatLike(StringView oldText, const Color& color) {
            if (oldText.empty() || oldText.front() != '#') {
                return UIText::FormatColor(color);
            }
            const bool upper = eastl::any_of(oldText.begin(), oldText.end(), [](char c) { return c >= 'A' && c <= 'F'; });
            const bool withAlpha = color.a != kOpaque || oldText.size() > 7;
            const int r = color.r;
            const int g = color.g;
            const int b = color.b;
            const int a = color.a;
            if (upper) {
                return withAlpha ? Format("#{:02X}{:02X}{:02X}{:02X}", r, g, b, a) : Format("#{:02X}{:02X}{:02X}", r, g, b);
            }
            return withAlpha ? Format("#{:02x}{:02x}{:02x}{:02x}", r, g, b, a) : Format("#{:02x}{:02x}{:02x}", r, g, b);
        }

    }  // namespace

    void ThemeDocument::Reset() {
        _staged.Clear();
        _themes.clear();
        _themeIds.clear();
        _defaultTheme = PoolString{};
        _tokens.clear();
        _pairs.clear();
        _lastThemeElement = pugi::xml_node{};
        _document.reset();
        _text.clear();
    }

    bool ThemeDocument::Load(StringView text, String& error) {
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

        // What UIThemes refuses is no colour of the table and stays in the file as it is
        size_t themeIndex = 0;
        for (const pugi::xml_node themeElement : root.children()) {
            if (themeElement.type() != pugi::node_element) {
                continue;
            }
            const size_t index = themeIndex++;
            if (StringView{themeElement.name()} != kThemeElement) {
                continue;
            }
            _lastThemeElement = themeElement;
            const StringView id = themeElement.attribute(kIdAttribute).value();
            if (id.empty()) {
                continue;
            }
            const PoolString themeId = PoolString::Intern(id);
            String themePath = kRootElement;
            StagedChanges::AppendChildPath(themePath, kThemeElement, index);

            size_t colorIndex = 0;
            for (const pugi::xml_node colorElement : themeElement.children()) {
                if (colorElement.type() != pugi::node_element) {
                    continue;
                }
                const size_t colorChild = colorIndex++;
                const StringView name = colorElement.attribute(kNameAttribute).value();
                const auto color = UIText::ParseColor(colorElement.attribute(kValueAttribute).value());
                if (StringView{colorElement.name()} != kColorElement || !UIThemes::IsValidToken(name) || !colorElement.attribute(kValueAttribute) || !color) {
                    continue;
                }
                Theme* theme = FindTheme(themeId);
                if (!theme) {
                    _themes.push_back(Theme{themeId, {}, {}, false});
                    _themeIds.push_back(themeId);
                    theme = &_themes.back();
                }
                if (FindEntry(*theme, name)) {
                    continue;
                }
                if (theme->elements.empty() || theme->elements.back() != themeElement) {
                    theme->elements.push_back(themeElement);
                }
                Entry entry{PoolString::Intern(name), colorElement, themePath, *color, {}};
                StagedChanges::AppendChildPath(entry.valueKey, kColorElement, colorChild);
                StagedChanges::AppendAttributeKey(entry.valueKey, kValueAttribute);
                theme->entries.push_back(eastl::move(entry));
                if (eastl::find(_tokens.begin(), _tokens.end(), theme->entries.back().name) == _tokens.end()) {
                    _tokens.push_back(theme->entries.back().name);
                }
            }
        }

        _defaultTheme = _themeIds.empty() ? PoolString{} : _themeIds.front();
        const StringView defaultId = root.attribute(kDefaultAttribute).value();
        for (const PoolString id : _themeIds) {
            if (id.ToStringView() == defaultId) {
                _defaultTheme = id;
            }
        }

        UIThemes reader;
        auto config = XmlConfig::Create();
        if (config.LoadFromString(text)) {
            reader.LoadFromXml(config.GetRoot());
            _pairs = reader.GetContrastPairs();
        }
        return true;
    }

    const ThemeDocument::Theme* ThemeDocument::FindTheme(PoolString id) const {
        for (const Theme& theme : _themes) {
            if (theme.id == id) {
                return &theme;
            }
        }
        return nullptr;
    }

    ThemeDocument::Theme* ThemeDocument::FindTheme(PoolString id) {
        return const_cast<Theme*>(static_cast<const ThemeDocument*>(this)->FindTheme(id));
    }

    const ThemeDocument::Entry* ThemeDocument::FindEntry(const Theme& theme, StringView token) {
        for (const Entry& entry : theme.entries) {
            if (entry.name.ToStringView() == token) {
                return &entry;
            }
        }
        return nullptr;
    }

    String ThemeDocument::CurrentText(const Entry& entry) const {
        if (!entry.element) {
            return entry.addedText;
        }
        const String* staged = _staged.Get(entry.valueKey);
        return staged ? *staged : String{entry.element.attribute(kValueAttribute).value()};
    }

    Vector<PoolString> ThemeDocument::GetTokens(PoolString theme) const {
        Vector<PoolString> names;
        if (const Theme* found = FindTheme(theme)) {
            for (const Entry& entry : found->entries) {
                names.push_back(entry.name);
            }
        }
        return names;
    }

    Optional<Color> ThemeDocument::GetOwnColor(PoolString theme, StringView token) const {
        const Theme* found = FindTheme(theme);
        const Entry* entry = found ? FindEntry(*found, token) : nullptr;
        return entry ? Optional<Color>(entry->color) : std::nullopt;
    }

    Optional<Color> ThemeDocument::GetColor(PoolString theme, StringView token) const {
        const Optional<Color> own = GetOwnColor(theme, token);
        return own ? own : GetOwnColor(_defaultTheme, token);
    }

    bool ThemeDocument::SetColor(PoolString theme, StringView token, const Color& color) {
        Theme* found = FindTheme(theme);
        if (!found) {
            return false;
        }
        const auto known = eastl::find_if(_tokens.begin(), _tokens.end(), [token](PoolString name) { return name.ToStringView() == token; });
        if (known == _tokens.end()) {
            return false;
        }
        for (Entry& entry : found->entries) {
            if (entry.name != *known) {
                continue;
            }
            if (!entry.element) {
                entry.addedText = FormatLike(entry.addedText, color);
            } else {
                const pugi::xml_attribute attribute = entry.element.attribute(kValueAttribute);
                const auto original = UIText::ParseColor(attribute.value());
                if (original && ColorsEqual(*original, color)) {
                    _staged.Remove(entry.valueKey);
                } else {
                    _staged.Set(entry.valueKey, attribute, FormatLike(CurrentText(entry), color));
                }
            }
            entry.color = color;
            return true;
        }

        // The new colour goes after the nearest earlier token of the order the theme has
        size_t position = 0;
        for (const PoolString earlier : _tokens) {
            if (earlier == *known) {
                break;
            }
            for (size_t i = 0; i < found->entries.size(); ++i) {
                if (found->entries[i].name == earlier) {
                    position = i + 1;
                }
            }
        }
        found->entries.insert(found->entries.begin() + position, Entry{*known, pugi::xml_node{}, {}, color, UIText::FormatColor(color)});
        return true;
    }

    bool ThemeDocument::DuplicateTheme(PoolString from, StringView newId, String& error) {
        const Theme* source = FindTheme(from);
        if (!source) {
            error = Format("there is no theme '{}'", from.ToStringView());
            return false;
        }
        if (!IsPlainId(newId)) {
            error = Format("'{}' is not a theme id: use letters, digits, '_', '.' and '-'", newId);
            return false;
        }
        const PoolString id = PoolString::Intern(newId);
        if (FindTheme(id)) {
            error = Format("the theme '{}' is in the file", newId);
            return false;
        }
        Theme copy{id, {}, {}, true};
        for (const Entry& entry : source->entries) {
            copy.entries.push_back(Entry{entry.name, pugi::xml_node{}, {}, entry.color, CurrentText(entry)});
        }
        _themes.push_back(eastl::move(copy));
        _themeIds.push_back(id);
        return true;
    }

    bool ThemeDocument::IsDirty() const {
        if (!_staged.IsEmpty()) {
            return true;
        }
        return eastl::any_of(_themes.begin(), _themes.end(),
                             [](const Theme& theme) { return theme.added || eastl::any_of(theme.entries.begin(), theme.entries.end(), [](const Entry& entry) { return !entry.element; }); });
    }

    bool ThemeDocument::Patch(String& out, String& error) const {
        Vector<XmlTextPatch::ElementEdit> edits;
        Vector<XmlTextPatch::Insertion> insertions;
        Vector<XmlTextPatch::NewElement> newThemes;
        for (const Theme& theme : _themes) {
            if (theme.added) {
                newThemes.push_back({kThemeElement, {{kIdAttribute, String{theme.id.ToStringView()}}}});
                continue;
            }
            // A run of added colours after one element is one insertion
            pugi::xml_node after;
            bool inRun = false;
            for (const Entry& entry : theme.entries) {
                if (entry.element) {
                    after = entry.element;
                    inRun = false;
                    if (const String* value = _staged.Get(entry.valueKey)) {
                        edits.push_back({entry.element, {{kValueAttribute, *value}}});
                    }
                    continue;
                }
                if (!inRun) {
                    insertions.push_back({after ? after.parent() : theme.elements.front(), after, {}});
                    inRun = true;
                }
                insertions.back().elements.push_back({kColorElement, {{kNameAttribute, String{entry.name.ToStringView()}}, {kValueAttribute, entry.addedText}}});
            }
        }
        if (!newThemes.empty()) {
            insertions.push_back({_document.document_element(), _lastThemeElement, eastl::move(newThemes)});
        }
        return XmlTextPatch::Apply(_text, edits, {}, insertions, out, error);
    }

    bool ThemeDocument::FillAddedThemes(String& text, String& error) const {
        pugi::xml_document written;
        if (!XmlTextPatch::Parse(text, written, error)) {
            return false;
        }
        Vector<XmlTextPatch::Insertion> insertions;
        for (const Theme& theme : _themes) {
            if (!theme.added) {
                continue;
            }
            // The new element is the last of its id: a file may hold a `<theme>` of the id with no colours
            pugi::xml_node element;
            for (const pugi::xml_node child : written.document_element().children(kThemeElement)) {
                if (StringView{child.attribute(kIdAttribute).value()} == theme.id.ToStringView()) {
                    element = child;
                }
            }
            XmlTextPatch::Insertion insertion{element, pugi::xml_node{}, {}};
            for (const Entry& entry : theme.entries) {
                insertion.elements.push_back({kColorElement, {{kNameAttribute, String{entry.name.ToStringView()}}, {kValueAttribute, entry.addedText}}});
            }
            insertions.push_back(eastl::move(insertion));
        }
        String result;
        if (!XmlTextPatch::Apply(text, {}, {}, insertions, result, error)) {
            return false;
        }
        text = eastl::move(result);
        return true;
    }

    bool ThemeDocument::ReadsBack(StringView text, String& error) const {
        auto config = XmlConfig::Create();
        if (!config.LoadFromString(text)) {
            error = "the new text does not parse";
            return false;
        }
        UIThemes table;
        table.LoadFromXml(config.GetRoot());
        for (const Theme& theme : _themes) {
            if (!table.SetTheme(theme.id)) {
                error = Format("the new text has no theme '{}'", theme.id.ToStringView());
                return false;
            }
            for (const Entry& entry : theme.entries) {
                const Optional<Color> read = table.Find(entry.name.ToStringView());
                if (!table.HasToken(theme.id, entry.name.ToStringView()) || !read || !ColorsEqual(*read, entry.color)) {
                    error = Format("the new text does not give the colour '{}' of the theme '{}'", entry.name.ToStringView(), theme.id.ToStringView());
                    return false;
                }
            }
        }
        return true;
    }

    bool ThemeDocument::BuildText(String& out, String& error) const {
        if (!IsDirty()) {
            out = _text;
            return true;
        }
        String result;
        if (!Patch(result, error) || !FillAddedThemes(result, error)) {
            return false;
        }
        // The result replaces a person's file: it is not given out unless it reads back to the table
        if (!ReadsBack(result, error)) {
            return false;
        }
        out = eastl::move(result);
        return true;
    }

}  // namespace BECore
