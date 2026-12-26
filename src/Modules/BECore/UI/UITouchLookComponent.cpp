#include "UITouchLookComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <Generated/UITouchLookComponent.gen.hpp>
#include <cmath>

namespace BECore {

    Vec2 UITouchLookComponent::MovementOf(const Vec2& from, const Vec2& to, float sensitivity) {
        const Vec2 movement = (to - from) * sensitivity;
        if (!std::isfinite(movement.x) || !std::isfinite(movement.y)) {
            return {};
        }
        return movement;
    }

    void UITouchLookComponent::OnHold(UIElement& /*owner*/, uint32_t which, float x, float y) {
        const Vec2 point{x, y};
        if (_which == which) {
            const Vec2 movement = MovementOf(_point, point, sensitivity);
            CoreManager::GetInputMap().AddMouseMovement(movement.x, movement.y);
        }
        _which = which;
        _point = point;
    }

    void UITouchLookComponent::OnHoldEnd(UIElement& /*owner*/, uint32_t which) {
        if (_which == which) {
            _which.reset();
        }
    }

    bool UITouchLookComponent::MakesInteractive() const {
        return true;
    }

    bool UITouchLookComponent::HoldsPointer() const {
        return true;
    }

}  // namespace BECore
