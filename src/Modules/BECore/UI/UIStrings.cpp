#include "UIStrings.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>

namespace BECore {

    namespace {

        constexpr StringView kConfigName = "UIStrings";
        constexpr StringView kLanguageElement = "language";
        constexpr StringView kStringElement = "string";

        /// The end of the reference that starts at @p open (the position of its `{`), or npos when it is not one: not `{#`, unclosed, or empty (`{#}`)
        size_t ReferenceEnd(StringView text, size_t open) {
            if (open + 1 >= text.size() || text[open + 1] != '#') {
                return StringView::npos;
            }
            const size_t close = text.find('}', open + 2);
            if (close == StringView::npos || close == open + 2) {
                return StringView::npos;
            }
            return close;
        }

        /// The key is any text without `}`, and not empty
        bool IsValidKey(StringView key) {
            return !key.empty() && key.find('}') == StringView::npos;
        }

    }  // namespace

    void UIStrings::Initialize() {
        const ConfigManager& configs = CoreManager::GetConfigManager();
        if (!configs.HasConfig(kConfigName)) {
            return;
        }
        for (const String& problem : LoadFromXml(configs.GetConfig(kConfigName))) {
            LOG_WARNING("UIStrings: {}", problem);
        }
    }

    bool UIStrings::Set(PoolString language, StringView key, StringView text) {
        if (language.Empty() || !IsValidKey(key)) {
            return false;
        }
        const PoolString pooledKey = PoolString::Intern(key);
        auto& strings = _tables.FindOrAdd(language).values;
        SyncLanguageView();  // a first language has just become the default

        const auto it = strings.find(pooledKey);
        if (it == strings.end()) {
            strings.emplace(pooledKey, String(text.data(), text.size()));
        } else if (StringView(it->second) == text) {
            return true;
        } else {
            it->second.assign(text.data(), text.size());
        }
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

    Optional<StringView> UIStrings::Find(StringView key) const {
        const String* text = _tables.Lookup(key);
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
            const size_t close = ReferenceEnd(text, i);
            if (close != StringView::npos) {
                return Reference{i, close + 1, text.substr(i + 2, close - i - 2)};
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
    void UIStrings::ResolveInto(StringView text, TString& result) {
        result.clear();
        size_t copied = 0;
        while (const auto reference = FindReference(text, copied)) {
            result.append(text.data() + copied, reference->begin - copied);
            if (const auto found = Find(reference->key)) {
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
        ResolveInto(text, result);
        return result;
    }

    void UIStrings::Resolve(StringView text, ArenaString& out) {
        out.reserve(text.size());
        ResolveInto(text, out);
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
                problems.push_back(Format("language '{}': the key '{}' has a '}}'", id, *key));
                return false;
            }
            const auto text = entry.GetAttribute("text");
            if (!text) {
                problems.push_back(Format("language '{}': the string '{}' has no text", id, *key));
                return false;
            }
            if (_tables.FindValue(language, *key)) {
                problems.push_back(Format("language '{}': the key '{}' is set twice, the first stays", id, *key));
                return false;
            }
            Set(language, *key, *text);
            return true;
        };
        return _tables.LoadFromXml(node, kSchema, loadString, [this](PoolString language) { SetDefaultLanguage(language); });
    }

}  // namespace BECore
