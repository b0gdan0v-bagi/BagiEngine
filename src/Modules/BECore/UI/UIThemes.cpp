#include "UIThemes.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIColor.h>

namespace BECore {

    namespace {

        constexpr StringView ConfigName = "UIThemes";
        constexpr StringView ThemeElement = "theme";
        constexpr StringView ColorElement = "color";

        bool IsLetter(char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        }

        bool IsDigit(char c) {
            return c >= '0' && c <= '9';
        }

    }  // namespace

    void UIThemes::Initialize() {
        const ConfigManager& configs = CoreManager::GetConfigManager();
        if (!configs.HasConfig(ConfigName)) {
            return;
        }
        for (const String& problem : LoadFromXml(configs.GetConfig(ConfigName))) {
            LOG_WARNING("UIThemes: {}", problem);
        }
    }

    bool UIThemes::IsValidToken(StringView token) {
        if (token.empty() || !IsLetter(token.front())) {
            return false;
        }
        for (const char c : token) {
            if (!IsLetter(c) && !IsDigit(c) && c != '_' && c != '-') {
                return false;
            }
        }
        return true;
    }

    bool UIThemes::Set(PoolString theme, StringView token, const Color& color) {
        if (theme.Empty() || !IsValidToken(token)) {
            return false;
        }
        const PoolString pooledToken = PoolString::Intern(token);
        auto& colors = _tables.FindOrAdd(theme).values;

        bool known = false;
        for (const PoolString name : _tokens) {
            if (name == pooledToken) {
                known = true;
                break;
            }
        }
        if (!known) {
            _tokens.push_back(pooledToken);
        }

        const auto it = colors.find(pooledToken);
        if (it == colors.end()) {
            colors.emplace(pooledToken, color);
        } else if (ColorsEqual(it->second, color)) {
            return true;
        } else {
            it->second = color;
        }
        _tables.Touch();
        return true;
    }

    void UIThemes::SetDefaultTheme(PoolString theme) {
        _tables.SetDefault(theme);
    }

    bool UIThemes::SetTheme(PoolString theme) {
        return _tables.SetCurrent(theme);
    }

    PoolString UIThemes::GetTheme() const {
        return _tables.GetCurrent();
    }

    bool UIThemes::HasTheme(PoolString theme) const {
        return _tables.Has(theme);
    }

    Optional<Color> UIThemes::Find(StringView token) const {
        const Color* color = _tables.Lookup(token);
        return color ? Optional<Color>(*color) : std::nullopt;
    }

    void UIThemes::Resolve(UIColor& color) {
        if (!color.HasToken()) {
            return;
        }
        if (const auto found = Find(color.token.ToStringView())) {
            static_cast<Color&>(color) = *found;
            return;
        }
        static_cast<Color&>(color) = kMissingTokenColor;
        for (const PoolString missing : _missing) {
            if (missing == color.token) {
                return;
            }
        }
        _missing.push_back(color.token);
        LOG_WARNING("UIThemes: the token '@{}' is in no theme, drawn in magenta", color.token.ToStringView());
    }

    bool UIThemes::HasToken(PoolString theme, StringView token) const {
        return _tables.FindValue(theme, token) != nullptr;
    }

    void UIThemes::Clear() {
        _tokens.clear();
        _missing.clear();
        _tables.Clear();
    }

    Vector<String> UIThemes::LoadFromXml(const XmlNode& node) {
        static constexpr UIKeyedTablesSchema Schema{ThemeElement, ColorElement, "colours", "a theme has no id, its colours are skipped",
                                                    [](StringView name) { return Format("unknown element '{}'", name); }};
        const auto loadColor = [this](PoolString theme, StringView id, const XmlNode& entry, Vector<String>& problems) {
            const auto token = entry.GetAttribute("name");
            if (!token || token->empty()) {
                problems.push_back(Format("theme '{}': a colour has no name", id));
                return false;
            }
            if (!IsValidToken(*token)) {
                problems.push_back(Format("theme '{}': '{}' is not a token name (letters, digits, '_' and '-', a letter first)", id, *token));
                return false;
            }
            const auto value = entry.GetAttribute("value");
            if (!value) {
                problems.push_back(Format("theme '{}': the colour '{}' has no value", id, *token));
                return false;
            }
            const auto color = UIText::ParseColor(*value);
            if (!color) {
                problems.push_back(Format("theme '{}': the colour '{}' has the value '{}', which is not a colour", id, *token, *value));
                return false;
            }
            if (HasToken(theme, *token)) {
                problems.push_back(Format("theme '{}': the colour '{}' is set twice, the first stays", id, *token));
                return false;
            }
            Set(theme, *token, *color);
            return true;
        };
        return _tables.LoadFromXml(node, Schema, loadColor, [this](PoolString theme) { SetDefaultTheme(theme); });
    }

}  // namespace BECore
