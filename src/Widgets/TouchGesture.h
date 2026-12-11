#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// How far a finger travels from where it came down before the press is a scroll and no longer a tap, in ImGui units. A finger is less exact than the
    /// mouse, whose own threshold in ImGui is 6.
    inline constexpr float kTouchDragThresholdUnits = 10.0f;

    /// How long a finger held still on one spot takes to count as a long press (the right click) and to show a tooltip, in seconds
    inline constexpr float kTouchLongPressSeconds = 0.5f;

    /// Where a press of a finger is: nothing pressed, pressed and undecided, dragging, or held still past kTouchLongPressSeconds
    CORE_ENUM(TouchPhase, uint8_t, Idle, Pending, Scrolling, LongPressed)

    /// One frame of the pointer, as the gesture machine reads it
    struct TouchSample {
        bool down = false;   ///< The primary button or the finger is down
        bool touch = false;  ///< The pointer is a touch screen's; a mouse never makes a gesture
        float x = 0.0f;      ///< ImGui units
        float y = 0.0f;
        float seconds = 0.0f;  ///< The length of this frame
    };

    /// What one sample did to the gesture
    struct TouchStep {
        TouchPhase phase = TouchPhase::Idle;
        bool scrollStarted = false;   ///< This step crossed the threshold; dx, dy are the whole travel since the press
        bool longPressFired = false;  ///< True on the one step that reached kTouchLongPressSeconds
        float dx = 0.0f;              ///< While Scrolling: how far the finger moved since the step before (since the press on scrollStarted)
        float dy = 0.0f;
    };

    /**
     * @brief Tells a tap, a drag and a long press of one finger apart. Pure: no ImGui and no clock, each sample carries its frame's seconds.
     *
     * A press of a touch source is Pending. Travelling kTouchDragThresholdUnits (as a distance, not per axis) makes it Scrolling for the rest of the
     * press; holding kTouchLongPressSeconds without that makes it LongPressed for the rest of the press, which then never scrolls. A frame that
     * reaches both limits at once is a scroll. A release or a sample of a mouse ends the press.
     */
    class TouchGesture {
    public:
        /// A pressed sample with a non-finite position or a negative or non-finite @c seconds changes nothing (the step is the current phase, with no
        /// event); a released one always ends the press, it carries no data
        TouchStep Update(const TouchSample& sample);

        /// Forgets the press, e.g. when the adapter is switched off
        void Reset();

        [[nodiscard]] TouchPhase GetPhase() const {
            return _phase;
        }

    private:
        TouchPhase _phase = TouchPhase::Idle;
        float _originX = 0.0f;
        float _originY = 0.0f;
        float _lastX = 0.0f;
        float _lastY = 0.0f;
        float _heldSeconds = 0.0f;
    };

}  // namespace BECore
