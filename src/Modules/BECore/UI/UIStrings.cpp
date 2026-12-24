#include "UIStrings.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/UI/UIVars.h>

namespace BECore {

    namespace {

        constexpr StringView kConfigName = "UIStrings";
        constexpr StringView kLanguageElement = "language";
        constexpr StringView kStringElement = "string";

        /// The reference that starts at @p open (the position of its `{`), or nothing: not `{#`, unclosed, or with an empty key or parameter
        Optional<UIStrings::Reference> ReferenceAt(StringView text, size_t open) {
            if (open + 1 >= text.size() || text[open + 1] != '#') {
                return std::nullopt;
            }
            const size_t close = text.find('}', open + 2);
            if (close == StringView::npos) {
                return std::nullopt;
            }
            const StringView body = text.substr(open + 2, close - open - 2);
            const size_t bar = body.find('|');
            const StringView key = body.substr(0, bar);
            const StringView parameter = bar == StringView::npos ? StringView{} : body.substr(bar + 1);
            if (key.empty() || (bar != StringView::npos && parameter.empty())) {
                return std::nullopt;
            }
            return UIStrings::Reference{open, close + 1, key, parameter};
        }

    }  // namespace

    bool UIStrings::IsValidKey(StringView key) {
        return !key.empty() && key.find_first_of("}|") == StringView::npos;
    }

    void UIStrings::Initialize() {
        const ConfigManager& configs = CoreManager::GetConfigManager();
        if (!configs.HasConfig(kConfigName)) {
            return;
        }
        for (const String& problem : LoadFromXml(configs.GetConfig(kConfigName))) {
            LOG_WARNING("UIStrings: {}", problem);
        }
    }

    UIStrings::Value* UIStrings::FindOrAddValue(PoolString language, StringView key, bool& added) {
        if (language.Empty() || !IsValidKey(key)) {
            return nullptr;
        }
        const PoolString pooledKey = PoolString::Intern(key);
        auto& strings = _tables.FindOrAdd(language).values;
        SyncLanguageView();  // a first language has just become the default

        auto it = strings.find(pooledKey);
        added = it == strings.end();
        if (added) {
            it = strings.emplace(pooledKey, Value{}).first;
        }
        return &it->second;
    }

    bool UIStrings::Set(PoolString language, StringView key, StringView text) {
        bool added = false;
        Value* value = FindOrAddValue(language, key, added);
        if (!value) {
            return false;
        }
        if (!added && value->has == 0 && StringView(value->plain) == text) {
            return true;
        }
        value->plain.assign(text.data(), text.size());
        value->forms.clear();
        value->has = 0;
        _tables.Touch();
        return true;
    }

    bool UIStrings::SetPlural(PoolString language, StringView key, UIPluralCategory category, StringView text) {
        bool added = false;
        Value* value = FindOrAddValue(language, key, added);
        if (!value) {
            return false;
        }
        const UIPlural::Categories bit = UIPlural::Bit(category);
        if ((value->has & bit) != 0 && StringView(value->forms[+category]) == text) {
            return true;
        }
        if (value->has == 0) {
            value->plain.clear();
            value->forms.resize(EnumUtils<UIPluralCategory>::Count());
        }
        value->forms[+category].assign(text.data(), text.size());
        value->has |= bit;
        _tables.Touch();
        return true;
    }

    bool UIStrings::Remove(PoolString language, StringView key) {
        if (!_tables.Remove(language, key)) {
            return false;
        }
        _tables.Touch();
        return true;
    }

    void UIStrings::SetDefaultLanguage(PoolString language) {
        if (_tables.SetDefault(language)) {
            SyncLanguageView();
        }
    }

    bool UIStrings::SetLanguage(PoolString language) {
        if (!_tables.SetCurrent(language)) {
            return false;
        }
        SyncLanguageView();
        return true;
    }

    PoolString UIStrings::GetLanguage() const {
        return _tables.GetCurrent();
    }

    bool UIStrings::HasLanguage(PoolString language) const {
        return _tables.Has(language);
    }

    const String* UIStrings::Answer(PoolString language, StringView key, StringView number) const {
        const Value* value = _tables.FindValue(language, key);
        if (!value) {
            return nullptr;
        }
        if (value->has == 0) {
            return &value->plain;
        }
        const Optional<UIPluralRule> rule = UIPlural::FindRule(language.ToStringView());
        if (!rule) {
            return nullptr;
        }
        const UIPluralCategory category = UIPlural::Categorize(*rule, number);
        return (value->has & UIPlural::Bit(category)) != 0 ? &value->forms[+category] : nullptr;
    }

    const String* UIStrings::Lookup(StringView key, StringView number) const {
        const PoolString current = GetLanguage();
        if (const String* text = Answer(current, key, number)) {
            return text;
        }
        const PoolString fallback = _tables.GetDefault();
        return fallback == current ? nullptr : Answer(fallback, key, number);
    }

    Optional<StringView> UIStrings::Find(StringView key) const {
        const String* text = Lookup(key, {});
        return text ? Optional<StringView>(StringView(text->data(), text->size())) : std::nullopt;
    }

    Optional<UIStrings::Reference> UIStrings::FindReference(StringView text, size_t from) {
        for (size_t i = from; i < text.size(); ++i) {
            if (text[i] != '{') {
                continue;
            }
            if (i + 1 < text.size() && text[i + 1] == '{') {
                ++i;  // `{{` is a literal brace, and a `#` after it is not a reference
                continue;
            }
            if (const Optional<Reference> reference = ReferenceAt(text, i)) {
                return reference;
            }
        }
        return std::nullopt;
    }

    void UIStrings::RecordMissing(StringView key) {
        const PoolString language = GetLanguage();
        for (const MissingString& missing : _missing) {
            if (missing.language == language && StringView(missing.key) == key) {
                return;
            }
        }
        _missing.push_back(MissingString{language, String(key.data(), key.size())});
    }

    template <typename TString>
    void UIStrings::ResolveInto(StringView text, const UIVars* variables, TString& result) {
        result.clear();
        size_t copied = 0;
        while (const auto reference = FindReference(text, copied)) {
            result.append(text.data() + copied, reference->begin - copied);
            StringView number;
            if (variables && !reference->parameter.empty()) {
                if (const auto name = PoolString::Find(reference->parameter)) {
                    number = variables->Get(*name);
                }
            }
            if (const String* found = Lookup(reference->key, number)) {
                result.append(found->data(), found->size());
            } else {
                RecordMissing(reference->key);
                result.append(reference->key.data(), reference->key.size());
            }
            copied = reference->end;
        }
        result.append(text.data() + copied, text.size() - copied);
    }

    String UIStrings::Resolve(StringView text) {
        String result;
        result.reserve(text.size());
        ResolveInto(text, nullptr, result);
        return result;
    }

    String UIStrings::Resolve(StringView text, const UIVars& variables) {
        String result;
        result.reserve(text.size());
        ResolveInto(text, &variables, result);
        return result;
    }

    void UIStrings::Resolve(StringView text, ArenaString& out) {
        out.reserve(text.size());
        ResolveInto(text, nullptr, out);
    }

    void UIStrings::Resolve(StringView text, const UIVars& variables, ArenaString& out) {
        out.reserve(text.size());
        ResolveInto(text, &variables, out);
    }

    Vector<UIStringGap> UIStrings::FindGaps() const {
        Vector<StringView> languages;
        Vector<UIStringGapSource> strings;
        for (const PoolString language : _tables.GetIds()) {
            const size_t index = languages.size();
            languages.push_back(language.ToStringView());
            const UnorderedPoolMap<Value>* values = _tables.FindValues(language);
            ASSERT(values, "a listed language has a table");
            for (const auto& [key, value] : *values) {
                strings.push_back({index, key.ToStringView(), value.has == 0, value.has});
            }
        }
        return FindUIStringGaps(languages, strings);
    }

    void UIStrings::Clear() {
        _missing.clear();
        _tables.Clear();
        SyncLanguageView();
    }

    void UIStrings::SyncLanguageView() {
        _languageView.language = GetLanguage();
        _languageView.defaultLanguage = _tables.GetDefault();
    }

    Vector<String> UIStrings::LoadFromXml(const XmlNode& node) {
        static constexpr UIKeyedTablesSchema kSchema{kLanguageElement, kStringElement, "strings", "a language has no id: its strings are skipped",
                                                     [](StringView name) { return Format("unknown element: {}", name); }};
        const auto loadString = [this](PoolString language, StringView id, const XmlNode& entry, Vector<String>& problems) {
            const auto key = entry.GetAttribute("key");
            if (!key || key->empty()) {
                problems.push_back(Format("language '{}': a string has no key", id));
                return false;
            }
            if (!IsValidKey(*key)) {
                problems.push_back(Format("language '{}': the key '{}' has a '}}' or a '|'", id, *key));
                return false;
            }
            const auto text = entry.GetAttribute("text");
            UIPlural::Categories written = 0;
            for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                if (entry.GetAttribute(UIPlural::GetName(category))) {
                    written |= UIPlural::Bit(category);
                }
            }
            if (!text && written == 0) {
                problems.push_back(Format("language '{}': the string '{}' has no text", id, *key));
                return false;
            }
            if (_tables.FindValue(language, *key)) {
                problems.push_back(Format("language '{}': the key '{}' is set twice, the first stays", id, *key));
                return false;
            }
            if (written == 0) {
                Set(language, *key, *text);
                return true;
            }
            if (text) {
                problems.push_back(Format("language '{}': the string '{}' has both a text and forms, the forms are read", id, *key));
            }
            if (!UIPlural::FindRule(id)) {
                problems.push_back(Format("language '{}': the string '{}' has forms, and the plural rules of the language are unknown", id, *key));
            }
            for (const UIPluralCategory category : EnumUtils<UIPluralCategory>::Values()) {
                if (const auto form = entry.GetAttribute(UIPlural::GetName(category))) {
                    SetPlural(language, *key, category, *form);
                }
            }
            return true;
        };
        return _tables.LoadFromXml(node, kSchema, loadString, [this](PoolString language) { SetDefaultLanguage(language); });
    }

}  // namespace BECore
