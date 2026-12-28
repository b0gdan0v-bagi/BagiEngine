#include "UIStatesComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVars.h>
#include <Generated/UIStatesComponent.gen.hpp>

namespace BECore {

    namespace {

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
        UIText::ForEachStateVariable(bind, [this](const UIText::StateVariablePart& entry) {
            const StringView variable = entry.variable.value_or(StringView{});
            if (entry.state.empty() || variable.empty()) {
                LOG_WARNING("UIStatesComponent: '{}' is not 'state:variable' and is ignored", entry.part);
                return true;
            }
            if (_bindings.size() == kMaxBindings) {
                LOG_WARNING("UIStatesComponent: at most {} states are bound, the rest of '{}' is ignored", kMaxBindings, bind);
                return false;
            }
            _bindings.push_back({PoolString::Intern(entry.state), PoolString::Intern(variable)});
            return true;
        });
    }

}  // namespace BECore
