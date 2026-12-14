#include "TouchGesture.h"

#include <cmath>

namespace BECore {

    TouchStep TouchGesture::Update(const TouchSample& sample) {
        TouchStep step;
        if (!sample.down || !sample.touch) {
            Reset();
            return step;
        }
        if (!std::isfinite(sample.x) || !std::isfinite(sample.y) || !std::isfinite(sample.seconds) || sample.seconds < 0.0f) {
            step.phase = _phase;
            return step;
        }

        if (_phase == TouchPhase::Idle) {
            _phase = TouchPhase::Pending;
            _originX = _lastX = sample.x;
            _originY = _lastY = sample.y;
            _heldSeconds = 0.0f;
            step.phase = _phase;
            return step;
        }

        if (_phase == TouchPhase::Pending) {
            _heldSeconds += sample.seconds;
            const float travelX = sample.x - _originX;
            const float travelY = sample.y - _originY;
            if (travelX * travelX + travelY * travelY >= kTouchDragThresholdUnits * kTouchDragThresholdUnits) {
                _phase = TouchPhase::Scrolling;
                step.scrollStarted = true;
                step.dx = travelX;
                step.dy = travelY;
            } else if (_heldSeconds >= kTouchLongPressSeconds) {
                _phase = TouchPhase::LongPressed;
                step.longPressFired = true;
            }
        } else if (_phase == TouchPhase::Scrolling) {
            step.dx = sample.x - _lastX;
            step.dy = sample.y - _lastY;
        }
        _lastX = sample.x;
        _lastY = sample.y;
        step.phase = _phase;
        return step;
    }

    void TouchGesture::Reset() {
        _phase = TouchPhase::Idle;
        _heldSeconds = 0.0f;
    }

}  // namespace BECore
