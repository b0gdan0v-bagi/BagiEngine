#include "UITouchButtonComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/UI/UIElement.h>
#include <Generated/UITouchButtonComponent.gen.hpp>

namespace BECore {

    UITouchButtonComponent::~UITouchButtonComponent() {
        _hold.Release();
    }

    void UITouchButtonComponent::OnHold(UIElement& owner, uint32_t which, float /*x*/, float /*y*/) {
        InputMap& map = CoreManager::GetInputMap();
        if (!_warned && !action.Empty() && !map.HasAction(action)) {
            _warned = true;
            LOG_WARNING("UITouchButtonComponent of '{}': the input map has no action '{}'", owner.name.ToStringView(), action.ToStringView());
        }
        _hold.Begin(which);
        // Last: the handlers of the action may do anything
        map.SetPointerAction(which, action, true);
    }

    void UITouchButtonComponent::OnHoldEnd(UIElement& /*owner*/, uint32_t which) {
        _hold.End(which);
    }

    bool UITouchButtonComponent::MakesInteractive() const {
        return true;
    }

    bool UITouchButtonComponent::HoldsPointer() const {
        return true;
    }

    bool UITouchButtonComponent::GivesStateLook() const {
        return true;
    }

}  // namespace BECore
