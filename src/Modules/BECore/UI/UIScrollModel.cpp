#include "UIScrollModel.h"

#include <BECore/UI/UIGeometryBounds.h>

namespace BECore {

    namespace {

        /// Parts of a notch that sum to a whole one may end short of it by a rounding error
        constexpr float kNotchTolerance = 1.0e-4f;

        /// The point of @p snapPoints, the ends of [0, @p maxOffset] among them, nearest to @p offset
        float Nearest(Span<const float> snapPoints, float maxOffset, float offset) {
            float best = offset <= maxOffset - offset ? 0.0f : maxOffset;
            for (const float point : snapPoints) {
                const float cut = std::clamp(UIBounds::Bound(point), 0.0f, maxOffset);
                if (std::abs(cut - offset) < std::abs(best - offset)) {
                    best = cut;
                }
            }
            return best;
        }

        /// The first such point past @p offset towards @p forward, @p offset itself when there is none
        float Next(Span<const float> snapPoints, float maxOffset, float offset, bool forward) {
            const float end = forward ? maxOffset : 0.0f;
            const auto isPast = [&](float point) { return forward ? point > offset + UIScrollModel::kStopDistance : point < offset - UIScrollModel::kStopDistance; };
            if (!isPast(end)) {
                return end;
            }
            float best = end;
            for (const float point : snapPoints) {
                const float cut = std::clamp(UIBounds::Bound(point), 0.0f, maxOffset);
                if (isPast(cut) && (forward ? cut < best : cut > best)) {
                    best = cut;
                }
            }
            return best;
        }

    }  // namespace

    float UIScrollModel::Cut(float offset) const {
        return std::clamp(UIBounds::Bound(offset), 0.0f, _maxOffset);
    }

    float UIScrollModel::Resist(float raw) const {
        const float length = std::max(_viewExtent, 1.0f);
        const auto resisted = [length](float past) { return length * (1.0f - 1.0f / (past * kRubberBand / length + 1.0f)); };
        if (raw < 0.0f) {
            return -resisted(-raw);
        }
        return raw > _maxOffset ? _maxOffset + resisted(raw - _maxOffset) : raw;
    }

    float UIScrollModel::Unresist(float offset) const {
        const float length = std::max(_viewExtent, 1.0f);
        const auto finger = [length](float shown) { return shown < length ? UIBounds::Bound(length * shown / ((length - shown) * kRubberBand)) : shown; };
        if (offset < 0.0f) {
            return -finger(-offset);
        }
        return offset > _maxOffset ? _maxOffset + finger(offset - _maxOffset) : offset;
    }

    void UIScrollModel::SetExtents(float maxOffset, float viewExtent) {
        _maxOffset = std::max(UIBounds::Bound(maxOffset), 0.0f);
        _viewExtent = std::max(UIBounds::Bound(viewExtent), 0.0f);
    }

    void UIScrollModel::Rest(float offset) {
        _offset = offset;
        _velocity = 0.0f;
        _phase = UIScrollPhase::Idle;
    }

    void UIScrollModel::Jump(float offset) {
        _notches = 0.0f;
        Rest(Cut(offset));
    }

    void UIScrollModel::Approach(UIScrollPhase phase, float target, float rate) {
        if (std::abs(target - _offset) <= kStopDistance) {
            Rest(target);
            return;
        }
        _target = target;
        _rate = rate;
        _velocity = (target - _offset) * rate;
        _phase = phase;
    }

    void UIScrollModel::AnimateTo(float offset) {
        _notches = 0.0f;
        Approach(UIScrollPhase::Glide, Cut(offset), kGlideRate);
    }

    void UIScrollModel::Stop() {
        Rest(_offset);
    }

    void UIScrollModel::FinishGlide() {
        if (_phase == UIScrollPhase::Glide) {
            Rest(Cut(_target));
        }
    }

    void UIScrollModel::BeginDrag() {
        _phase = UIScrollPhase::Dragging;
        _velocity = 0.0f;
        _notches = 0.0f;
        _raw = Unresist(_offset);
        _sampled = _offset;
        _samplesTaken = 0;
    }

    void UIScrollModel::Drag(float delta) {
        if (_phase != UIScrollPhase::Dragging) {
            return;
        }
        _raw = UIBounds::Bound(_raw + UIBounds::Bound(delta));
        _offset = Resist(_raw);
    }

    void UIScrollModel::TakeSample(float seconds) {
        _samples[_samplesTaken % kSampleCount] = {seconds, _offset - _sampled};
        ++_samplesTaken;
        _sampled = _offset;

        float time = 0.0f;
        float distance = 0.0f;
        const size_t held = std::min(_samplesTaken, kSampleCount);
        for (size_t back = 1; back <= held && time < kVelocityWindow; ++back) {
            const Sample& sample = _samples[(_samplesTaken - back) % kSampleCount];
            time += sample.seconds;
            distance += sample.distance;
        }
        _velocity = UIBounds::Bound(distance / time);
    }

    void UIScrollModel::StartSpring(bool toStart) {
        _springToStart = toStart;
        _phase = UIScrollPhase::Spring;
    }

    void UIScrollModel::EndDrag(Span<const float> snapPoints) {
        if (_phase != UIScrollPhase::Dragging) {
            return;
        }
        float velocity = std::clamp(_velocity, -kMaxVelocity, kMaxVelocity);
        if (std::abs(velocity) < kMinFlingVelocity) {
            velocity = 0.0f;
        }
        if (_offset < 0.0f || _offset > _maxOffset) {
            const bool toStart = _offset < 0.0f;
            // A speed back towards the content would carry the spring through the end it returns to
            _velocity = (toStart ? velocity < 0.0f : velocity > 0.0f) ? velocity : 0.0f;
            StartSpring(toStart);
        } else if (!snapPoints.empty()) {
            const float target = Nearest(snapPoints, _maxOffset, Cut(_offset + velocity / kFlingDecay));
            Approach(UIScrollPhase::Settle, target, (target - _offset) * velocity > 0.0f ? kFlingDecay : kGlideRate);
        } else if (velocity != 0.0f) {
            _velocity = velocity;
            _phase = UIScrollPhase::Fling;
        } else {
            Rest(_offset);
        }
    }

    void UIScrollModel::Wheel(float notches, Span<const float> snapPoints) {
        const float turned = UIBounds::Bound(notches);
        if (_phase == UIScrollPhase::Dragging || turned == 0.0f) {
            return;
        }
        float target = _phase == UIScrollPhase::Glide ? Cut(_target) : Cut(_offset);
        if (snapPoints.empty()) {
            target = Cut(target + turned * kWheelStep);
        } else {
            _notches = _notches * turned < 0.0f ? turned : _notches + turned;
            const float whole = std::trunc(_notches + std::copysign(kNotchTolerance, _notches));
            if (whole == 0.0f) {
                return;
            }
            _notches -= whole;
            // No wheel turns past more points than there are, the ends included
            const float steps = std::min(std::abs(whole), static_cast<float>(snapPoints.size() + 1));
            for (float step = 0.0f; step < steps; ++step) {
                target = Next(snapPoints, _maxOffset, target, whole > 0.0f);
            }
        }
        Approach(UIScrollPhase::Glide, target, kGlideRate);
    }

    bool UIScrollModel::CanWheel(float notches) const {
        const float from = _phase == UIScrollPhase::Glide ? Cut(_target) : Cut(_offset);
        if (notches > 0.0f) {
            return from < _maxOffset - kStopDistance;
        }
        return notches < 0.0f && from > kStopDistance;
    }

    void UIScrollModel::Coast(float seconds) {
        if (_offset < 0.0f || _offset > _maxOffset) {
            StartSpring(_offset < 0.0f);
            Bounce(seconds);
            return;
        }
        const float decay = std::exp(-kFlingDecay * seconds);
        const float travel = _velocity * (1.0f - decay) / kFlingDecay;
        const bool toStart = _velocity < 0.0f;
        const float room = (toStart ? 0.0f : _maxOffset) - _offset;
        if (std::abs(travel) >= std::abs(room)) {
            // The end is reached inside this step: the spring takes over at that moment, so where it goes does not depend on the step
            const float part = room * kFlingDecay / _velocity;
            const float reached = part < 1.0f ? -std::log(1.0f - part) / kFlingDecay : seconds;
            _velocity -= kFlingDecay * room;
            _offset += room;
            StartSpring(toStart);
            Bounce(std::max(seconds - reached, 0.0f));
            return;
        }
        _offset += travel;
        _velocity *= decay;
        if (std::abs(_velocity) < kStopVelocity) {
            Rest(_offset);
        }
    }

    void UIScrollModel::Bounce(float seconds) {
        const float end = _springToStart ? 0.0f : _maxOffset;
        const float away = _offset - end;
        const float slope = _velocity + kSpringRate * away;
        const float decay = std::exp(-kSpringRate * seconds);
        _offset = end + (away + slope * seconds) * decay;
        _velocity = (_velocity - kSpringRate * slope * seconds) * decay;
        if (std::abs(_offset - end) < kStopDistance && std::abs(_velocity) < kStopVelocity) {
            Rest(end);
        }
    }

    bool UIScrollModel::Advance(float seconds) {
        const float time = std::clamp(UIBounds::Bound(seconds), 0.0f, kMaxAdvanceSeconds);
        if (_phase == UIScrollPhase::Idle) {
            _offset = Cut(_offset);  // the content may have shrunk under it
        } else if (_phase == UIScrollPhase::Dragging) {
            if (time > 0.0f) {
                TakeSample(time);
            }
        } else if (_phase == UIScrollPhase::Fling) {
            Coast(time);
        } else if (_phase == UIScrollPhase::Spring) {
            Bounce(time);
        } else {
            const float target = Cut(_target);
            _offset = target + (_offset - target) * std::exp(-_rate * time);
            _velocity = (target - _offset) * _rate;
            if (std::abs(target - _offset) <= kStopDistance) {
                Rest(target);
            }
        }
        return _phase != UIScrollPhase::Idle;
    }

}  // namespace BECore
