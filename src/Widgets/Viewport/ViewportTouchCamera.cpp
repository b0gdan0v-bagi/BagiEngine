#include "ViewportTouchCamera.h"

#include <cmath>

namespace BECore {

    namespace {

        float Distance(Vec2 a, Vec2 b) {
            return std::hypot(a.x - b.x, a.y - b.y);
        }

        Vec2 Midpoint(Vec2 a, Vec2 b) {
            return {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        }

    }  // namespace

    void ViewportTouchCamera::Reset() {
        _gesture.Reset();
        _active = false;
        _ignored = false;
        _taken = false;
        _pinched = false;
        _pinching = false;
    }

    ViewportTouchResult ViewportTouchCamera::Step(const ViewportTouchInput& input) {
        const TouchSample& finger = input.finger;
        if (!finger.touch || !input.enabled) {
            // A press that begins while disabled stays foreign after the viewport is enabled again
            const bool fingerDown = finger.touch && finger.down;
            Reset();
            _ignored = fingerDown;
            return {};
        }

        if (!finger.down) {
            // The busy flag is measured before the gizmos of this frame run, so a press they took can be busy only on the release frame
            if (_active && input.busy) {
                _taken = true;
            }
            ViewportTouchResult result;
            result.tap = _active && !_taken && !_pinched && _gesture.GetPhase() == TouchPhase::Pending;
            result.taken = _active && !result.tap;
            Reset();
            return result;
        }

        const bool twoFingers = input.fingerCount >= 2;
        if (!std::isfinite(finger.x) || !std::isfinite(finger.y) || !std::isfinite(finger.seconds) || (twoFingers && (!input.first.IsFinite() || !input.second.IsFinite()))) {
            ViewportTouchResult unchanged;
            unchanged.panning = _active && !_taken && (_pinched || (input.oneFingerPans && _gesture.GetPhase() == TouchPhase::Scrolling));
            unchanged.taken = _active && (_taken || _pinched || _gesture.GetPhase() != TouchPhase::Pending);
            return unchanged;
        }

        if (_ignored) {
            return {};
        }
        if (!_active) {
            if (!input.pressOnImage) {
                _ignored = true;
                return {};
            }
            _active = true;
        }

        if (input.busy) {
            _taken = true;
        }
        const TouchStep step = _gesture.Update(finger);

        ViewportTouchResult result;
        if (_taken) {
            result.taken = true;
            return result;
        }
        // A long press is its own gesture only for a finger that would pan; a finger that does something else is held still on purpose
        if (!_pinched && twoFingers && (step.phase == TouchPhase::Pending || step.phase == TouchPhase::Scrolling || !input.oneFingerPans)) {
            _pinched = true;
            _pinching = false;
        }
        if (_pinched) {
            result = Pinch(input);
        } else if (step.phase == TouchPhase::Scrolling && input.oneFingerPans) {
            result.pan = {step.dx, step.dy};
            result.panning = true;
        }
        result.taken = _pinched || step.phase != TouchPhase::Pending;
        return result;
    }

    ViewportTouchResult ViewportTouchCamera::Pinch(const ViewportTouchInput& input) {
        ViewportTouchResult result;
        result.panning = true;
        if (input.fingerCount < 2) {
            // The finger that stays down after a pinch pans nothing; a second one put down again starts from its own distance
            _pinching = false;
            return result;
        }
        const float distance = Distance(input.first, input.second);
        const Vec2 mid = Midpoint(input.first, input.second);
        result.zoomAt = mid;
        if (_pinching) {
            result.pan = mid - _lastMid;
            if (distance >= kPinchMinDistanceUnits && _lastDistance >= kPinchMinDistanceUnits) {
                result.zoomFactor = distance / _lastDistance;
            }
        }
        _pinching = true;
        _lastDistance = distance;
        _lastMid = mid;
        return result;
    }

}  // namespace BECore
