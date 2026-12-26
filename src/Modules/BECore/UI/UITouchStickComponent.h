#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIComponent.h>

namespace BECore {

    /**
     * @brief An on-screen stick, as a component: a round base in the middle of its element and a knob that follows the finger. It feeds two axes of the input map, so a script reads them with
     * `input:axis` as it reads a gamepad's stick.
     *
     * `<element type="UIElement" name="Stick" width="200" height="200"><components><component type="UITouchStickComponent" axisX="MoveX" axisY="MoveY"/></components></element>`
     *
     * The base is the largest square of the element's rect. A pointer that goes down on the element holds it (`UIComponent::HoldsPointer`), so it goes on following outside the rect. The value is
     * the offset of the pointer from the centre in radii of the base, +y down as a gamepad's, no longer than 1; inside `deadzone` it is 0, and the rest of the way is rescaled to 0..1. The knob
     * shows the offset without the deadzone. The release takes the values back. Either axis may be empty; a name the map does not have, or one bound to the mouse, takes no value and is logged once.
     * Every holder of one axis competes with the others (`InputMap`).
     *
     * `baseColor` and `knobColor` are derived when left transparent.
     */
    class UITouchStickComponent : public UIComponent {
        BE_CLASS(UITouchStickComponent)
    public:
        UITouchStickComponent() = default;
        ~UITouchStickComponent() override;

        static constexpr float kDefaultDeadzone = 0.2f;
        static constexpr float kKnobShare = 0.45f;  ///< the diameter of the knob to that of the base
        static constexpr Color kBaseFallback{255, 255, 255, 48};
        static constexpr Color kKnobFallback{240, 240, 240, 192};

        BE_REFLECT_FIELD PoolString axisX;  ///< the axis the horizontal offset feeds, empty for none
        BE_REFLECT_FIELD PoolString axisY;  ///< ... and the vertical one
        BE_REFLECT_FIELD float deadzone = kDefaultDeadzone;
        BE_REFLECT_FIELD UIColor baseColor;
        BE_REFLECT_FIELD UIColor knobColor;

        /// The offset of a point from the centre of a stick laid out in @p area, in radii of the base, no longer than 1. Zero for an empty rect or a point that is not finite
        [[nodiscard]] static Vec2 OffsetAt(const Rect& area, float x, float y);

        /// The axis values of @p offset (of OffsetAt()) with the radial @p deadzone, 0..1, taken out: the direction is kept
        [[nodiscard]] static Vec2 ApplyDeadzone(const Vec2& offset, float deadzone);

        /// The square of the knob at @p offset in a stick laid out in @p area; it stays inside the base
        [[nodiscard]] static Rect KnobRect(const Rect& area, const Vec2& offset);

        /// Where the knob stands now, zero at rest
        [[nodiscard]] const Vec2& GetOffset() const {
            return _offset;
        }

        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        void OnHold(UIElement& owner, uint32_t which, float x, float y) override;
        void OnHoldEnd(UIElement& owner, uint32_t which) override;
        [[nodiscard]] bool MakesInteractive() const override;
        [[nodiscard]] bool HoldsPointer() const override;
        void ApplyTheme(UIThemes& themes) override;

    private:
        void Release();
        void WarnOfBadAxis(const UIElement& owner);

        Vec2 _offset;
        Optional<uint32_t> _which;   ///< the pointer whose values are in the map
        uint32_t _releaseCount = 0;  ///< of InputMap when it fed: a later release of all pointers took the values already
        bool _warned = false;
    };

}  // namespace BECore
