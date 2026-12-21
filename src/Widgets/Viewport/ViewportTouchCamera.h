#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <Widgets/TouchGesture.h>

namespace BECore {

    /// Two fingers closer than this (ImGui units) tell no zoom from a tremor: the pinch keeps its fingers and gives the factor 1
    inline constexpr float kPinchMinDistanceUnits = 24.0f;

    /// One frame of finger input for the camera of the editor viewport. Screen positions are ImGui's screen units.
    struct ViewportTouchInput {
        TouchSample finger;         ///< The first finger, as ImGui sees it (the synthesized mouse), with this frame's seconds
        size_t fingerCount = 0;     ///< Fingers that are down (ViewportFingers::Count)
        Vec2 first;                 ///< ViewportFingers::Position(0), read when fingerCount is 2
        Vec2 second;                ///< ViewportFingers::Position(1)
        bool enabled = false;       ///< The Edit target owns the pointer; a press that begins while this is false is ignored until the finger is up
        bool pressOnImage = false;  ///< Read on the frame the press begins: it began on the image's hit area
        bool busy = false;          ///< A gizmo, collider or UI handle drag is going: the press is its, not the camera's
        bool oneFingerPans = true;  ///< False while one finger is someone else's (a document's tool): it pans nothing and a second one pinches even a long press
    };

    struct ViewportTouchResult {
        Vec2 pan;                 ///< Screen units to move the image by this frame
        float zoomFactor = 1.0f;  ///< Multiply the zoom by this about zoomAt
        Vec2 zoomAt;              ///< Screen units: the midpoint of the pinch
        bool panning = false;     ///< A one-finger pan or a pinch is in force, or was in this press: the gizmos get no press
        bool tap = false;         ///< True on the release frame of a press that was a plain tap: the edit click goes here
        bool taken = false;       ///< This press can no longer be a tap (a pan, a pinch, a long press, a busy drag)
    };

    /**
     * @brief What a finger does to the viewport camera: one finger pans (unless the input says no), two pinch, a still release is a tap. Pure: no ImGui, no window.
     *
     * A press that does not begin on the image, or begins while the viewport is not enabled, is ignored until its finger is up. A pinch spends the
     * press: the finger that stays down pans nothing and the release is no tap. A mouse sample drops everything.
     */
    class ViewportTouchCamera {
    public:
        ViewportTouchResult Step(const ViewportTouchInput& input);

        /// Forgets the press; no tap comes out of it
        void Reset();

        /// A press is being followed (not ignored, not released)
        [[nodiscard]] bool IsActive() const {
            return _active;
        }

    private:
        ViewportTouchResult Pinch(const ViewportTouchInput& input);

        TouchGesture _gesture;
        bool _active = false;
        bool _ignored = false;   ///< The current press is not ours, until its finger is up
        bool _taken = false;     ///< A busy drag had the press
        bool _pinched = false;   ///< A second finger spent the press
        bool _pinching = false;  ///< Two fingers are down now, so the distance of the frame before is valid
        float _lastDistance = 0.0f;
        Vec2 _lastMid;
    };

}  // namespace BECore
