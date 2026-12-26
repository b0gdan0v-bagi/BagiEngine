#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIComponent.h>

namespace BECore {

    /**
     * @brief An on-screen button that holds an action of the input map while a finger is on it, as a component: a script reads it with `input:down` as it reads a key, and the action emits its
     * `ActionEvent` when it goes down.
     *
     * `<element type="UIElement" name="Jump" width="120" height="120" color="255,255,255,48"><components><component type="UITouchButtonComponent" action="Jump"/></components></element>`
     *
     * A pointer that goes down on the element holds it (`UIComponent::HoldsPointer`), so the action stays down until that pointer lifts, also off the rect. It is no click: a `UIInputClicker` beside
     * it emits nothing and only disables. The look is the element's own box in its pressed state. An action the map does not have is logged once.
     */
    class UITouchButtonComponent : public UIComponent {
        BE_CLASS(UITouchButtonComponent)
    public:
        UITouchButtonComponent() = default;
        ~UITouchButtonComponent() override;

        BE_REFLECT_FIELD PoolString action;

        void OnHold(UIElement& owner, uint32_t which, float x, float y) override;
        void OnHoldEnd(UIElement& owner, uint32_t which) override;
        [[nodiscard]] bool MakesInteractive() const override;
        [[nodiscard]] bool HoldsPointer() const override;
        [[nodiscard]] bool GivesStateLook() const override;

    private:
        void Release();

        Optional<uint32_t> _which;   ///< the pointer that holds the action in the map
        uint32_t _releaseCount = 0;  ///< of InputMap when it fed: a later release of all pointers took the action already
        bool _warned = false;
    };

}  // namespace BECore
