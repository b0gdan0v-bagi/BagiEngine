#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/UI/UIComponent.h>

namespace BECore {

    /**
     * @brief A look area, as a component: a finger dragged over its element moves the mouse of the input map, so every mouse axis (`LookX`, `LookY`) reads the drag and a script needs no second
     * path.
     *
     * `<element type="UIElement" name="Look" width="400" height="400"><components><component type="UITouchLookComponent" sensitivity="1"/></components></element>`
     *
     * The movement is the drag in canvas units times `sensitivity` (negative inverts), so a canvas that scales with the screen turns the same on any phone; the rows of the input map scale it
     * further. The press moves nothing. A pointer that goes down on the element holds it (`UIComponent::HoldsPointer`), so the drag goes on outside the rect, and a control drawn above keeps its
     * own finger: the area goes below the sticks and buttons. It draws nothing of its own.
     */
    class UITouchLookComponent : public UIComponent {
        BE_CLASS(UITouchLookComponent)
    public:
        UITouchLookComponent() = default;
        ~UITouchLookComponent() override = default;

        static constexpr float kDefaultSensitivity = 1.0f;

        BE_REFLECT_FIELD float sensitivity = kDefaultSensitivity;  ///< mouse movement for each canvas unit of the drag

        /// The mouse movement of a drag from @p from to @p to, in canvas units. Zero when it would not be finite, so no NaN reaches what the mouse axes turn
        [[nodiscard]] static Vec2 MovementOf(const Vec2& from, const Vec2& to, float sensitivity);

        void OnHold(UIElement& owner, uint32_t which, float x, float y) override;
        void OnHoldEnd(UIElement& owner, uint32_t which) override;
        [[nodiscard]] bool MakesInteractive() const override;
        [[nodiscard]] bool HoldsPointer() const override;

    private:
        Optional<uint32_t> _which;  ///< the pointer that drags
        Vec2 _point;                ///< ... and where it was last
    };

}  // namespace BECore
