#include "UIStatesComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Utils/AsciiText.h>
#include <Generated/UIStatesComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr char kBindingSeparator = ';';
        constexpr char kVariableSeparator = ':';
        constexpr StringView kOnValue = "true";

    }  // namespace

    bool UIStatesComponent::IsBoundOn(PoolString state) const {
        ParseIfChanged();
        return std::any_of(_bindings.begin(), _bindings.end(), [state](const Binding& binding) { return binding.state == state && CoreManager::GetUIVars().Get(binding.variable) == kOnValue; });
    }

    void UIStatesComponent::ForEachBoundOn(FunctionRef<void(PoolString)> visit) const {
        ParseIfChanged();
        for (const Binding& binding : _bindings) {
            if (CoreManager::GetUIVars().Get(binding.variable) == kOnValue) {
                visit(binding.state);
            }
        }
    }

    void UIStatesComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        const auto& authored = static_cast<const UIStatesComponent&>(from);
        authored.ParseIfChanged();
        // The item takes the pairs the template read and parses nothing: a scroll allocates nothing, and a bad part is warned of once
        bind = authored.bind;
        _parsed = authored.bind;
        _bindings = authored._bindings;
        for (Binding& binding : _bindings) {
            scope.BindName(binding.variable, binding.variable);
        }
    }

    void UIStatesComponent::ParseIfChanged() const {
        if (_parsed == bind) {
            return;
        }
        _parsed = bind;
        _bindings.clear();
        for (const StringView rawPart : StringUtils::Split(StringView(bind), kBindingSeparator)) {
            const StringView part = AsciiText::TrimBlanks(rawPart);
            if (part.empty()) {
                continue;
            }
            const size_t colon = part.find(kVariableSeparator);
            const StringView state = AsciiText::TrimBlanks(part.substr(0, colon));
            const StringView variable = colon == StringView::npos ? StringView{} : AsciiText::TrimBlanks(part.substr(colon + 1));
            if (state.empty() || variable.empty()) {
                LOG_WARNING("UIStatesComponent: '{}' is not 'state:variable' and is ignored", part);
                continue;
            }
            if (_bindings.size() == kMaxBindings) {
                LOG_WARNING("UIStatesComponent: at most {} states are bound, the rest of '{}' is ignored", kMaxBindings, bind);
                break;
            }
            _bindings.push_back({PoolString::Intern(state), PoolString::Intern(variable)});
        }
    }

}  // namespace BECore
