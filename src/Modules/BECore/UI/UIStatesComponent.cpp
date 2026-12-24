#include "UIStatesComponent.h"

#include <BECore/GameManager/CoreManager.h>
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
        if (_parsed != bind) {
            Parse();
        }
        return std::any_of(_bindings.begin(), _bindings.end(), [state](const Binding& binding) { return binding.state == state && CoreManager::GetUIVars().Get(binding.variable) == kOnValue; });
    }

    void UIStatesComponent::Parse() const {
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
