#include "UIThemes.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIColor.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kConfigName = "UIThemes";
        constexpr StringView kThemeElement = "theme";
        constexpr StringView kColorElement = "color";
        constexpr StringView kContrastElement = "contrast";
        constexpr float kMinRatio = 1.0f;   // a colour on itself
        constexpr float kMaxRatio = 21.0f;  // black on white

        bool IsLetter(char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        }

        bool IsDigit(char c) {
            return c >= '0' && c <= '9';
        }

    }  // namespace

    void UIThemes::Initialize() {
        const ConfigManager& configs = CoreManager::GetConfigManager();
        if (!configs.HasConfig(kConfigName)) {
            return;
        }
        for (const String& problem : LoadFromXml(configs.GetConfig(kConfigName))) {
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

    Optional<Color> UIThemes::Find(PoolString token) const {
        const Color* color = _tables.Lookup(token);
        return color ? Optional<Color>(*color) : std::nullopt;
    }

    void UIThemes::Resolve(UIColor& color) {
        if (!color.HasToken()) {
            return;
        }
        if (const auto found = Find(color.token)) {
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

    bool UIThemes::Remove(PoolString theme, StringView token) {
        const Optional<Color> before = Find(token);
        if (!_tables.Remove(theme, token)) {
            return false;
        }
        DropUndefinedTokens();
        const Optional<Color> after = Find(token);
        if (before.has_value() != after.has_value() || (before && !ColorsEqual(*before, *after))) {
            _tables.Touch();
        }
        return true;
    }

    bool UIThemes::RemoveTheme(PoolString theme) {
        if (!_tables.RemoveTable(theme)) {
            return false;
        }
        DropUndefinedTokens();
        return true;
    }

    void UIThemes::DropUndefinedTokens() {
        const auto isDefined = [this](PoolString token) {
            for (const PoolString id : _tables.GetIds()) {
                if (HasToken(id, token.ToStringView())) {
                    return true;
                }
            }
            return false;
        };
        _tokens.erase(eastl::remove_if(_tokens.begin(), _tokens.end(), [&isDefined](PoolString token) { return !isDefined(token); }), _tokens.end());
    }

    Optional<float> UIThemes::GetContrast(PoolString theme, const UIContrastPair& pair) const {
        const auto colorOf = [this, theme](PoolString token) -> const Color* {
            const Color* own = _tables.FindValue(theme, token.ToStringView());
            return own ? own : _tables.FindValue(_tables.GetDefault(), token.ToStringView());
        };
        const Color* text = colorOf(pair.text);
        const Color* plate = colorOf(pair.on);
        if (!text || !plate) {
            return std::nullopt;
        }
        return WcagContrastRatio(*text, *plate);
    }

    void UIThemes::Clear() {
        _tokens.clear();
        _missing.clear();
        _pairs.clear();
        _tables.Clear();
    }

    Vector<String> UIThemes::LoadFromXml(const XmlNode& node) {
        static constexpr UIKeyedTablesSchema kSchema{
            kThemeElement, kColorElement, "colours", "a theme has no id, its colours are skipped", [](StringView name) { return Format("unknown element '{}'", name); }, kContrastElement};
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
        Vector<String> problems = _tables.LoadFromXml(node, kSchema, loadColor, [this](PoolString theme) { SetDefaultTheme(theme); });
        for (const XmlNode child : node.Children()) {
            if (child.Name() == kContrastElement) {
                if (auto problem = LoadContrastPair(child)) {
                    problems.push_back(UIText::TidyMessage(StringView(*problem)));
                }
            }
        }
        return problems;
    }

    Optional<String> UIThemes::LoadContrastPair(const XmlNode& entry) {
        const auto text = entry.GetAttribute("text");
        const auto on = entry.GetAttribute("on");
        if (!text || text->empty() || !on || on->empty()) {
            return String("a contrast has no text or no on, it is skipped");
        }
        if (!IsValidToken(*text) || !IsValidToken(*on)) {
            return Format("the contrast '{}' on '{}' names a token that is not a token name, it is skipped", *text, *on);
        }
        UIContrastPair pair{PoolString::Intern(*text), PoolString::Intern(*on), kWcagAa};
        if (const auto minText = entry.GetAttribute("min")) {
            const auto ratio = UIText::ParseFiniteFloat(*minText);
            if (!ratio || *ratio < kMinRatio || *ratio > kMaxRatio) {
                return Format("the contrast '{}' on '{}' has the min '{}', which is not a number from 1 to 21, it is skipped", *text, *on, *minText);
            }
            pair.minRatio = *ratio;
        }
        for (const UIContrastPair& known : _pairs) {
            if (known.text == pair.text && known.on == pair.on) {
                return Format("the contrast '{}' on '{}' is declared twice, the first stays", *text, *on);
            }
        }
        _pairs.push_back(pair);
        return std::nullopt;
    }

}  // namespace BECore
