#include "ClipTrack.h"

#include <cmath>

namespace BECore {

    float PositiveOrZero(float value) {
        return value > 0.0f && std::isfinite(value) ? value : 0.0f;
    }

    float ClipTime(double time, float duration, bool loop) {
        if (!(duration > 0.0f)) {
            return 0.0f;
        }
        if (!loop) {
            return static_cast<float>(eastl::clamp(time, 0.0, static_cast<double>(duration)));
        }
        double wrapped = std::fmod(time, static_cast<double>(duration));
        if (wrapped < 0.0) {
            wrapped += duration;
        }
        // Rounding to float may reach the end, which of a loop is its start
        const float result = static_cast<float>(wrapped);
        return result < duration ? result : 0.0f;
    }

    ClipStep ClipHead::Advance(float seconds, float duration) {
        ClipStep step;
        if (!clip) {
            return step;
        }
        step.from = time;
        step.includesFrom = isAtStart;
        // In doubles: a long step at a high speed is past what a float holds
        step.length = static_cast<double>(seconds) * speed;
        const double next = static_cast<double>(time) + step.length;
        time = ClipTime(next, duration, loop);
        isAtStart = false;
        step.to = time;
        if (loop && duration > 0.0f) {
            step.wraps = std::round((next - step.to) / duration);
        }
        return step;
    }

    void ClipHead::Seek(float seconds, float duration) {
        if (clip && std::isfinite(seconds)) {
            time = ClipTime(seconds, duration, loop);
            isAtStart = false;
        }
    }

    bool ClipHead::IsFinished(float duration) const {
        return clip && !loop && time >= duration;
    }

    bool ClipHead::CanMove(float duration) const {
        return clip && speed > 0.0f && duration > 0.0f && (loop || time < duration);
    }

    void ClipFadeTrack::Stop(float fade, FunctionRef<void()> freeze) {
        if (!current.clip) {
            // A fade out that runs is not started over, or a Stop() every frame would never end it
            if (!(PositiveOrZero(fade) > 0.0f)) {
                fadeDuration = 0.0f;
            }
            return;
        }
        BeginFade(fade, freeze);
        current = {};
    }

    ClipStep ClipFadeTrack::AdvanceOutgoing(float seconds, float duration) {
        return isFromFrozen ? ClipStep{} : outgoing.Advance(seconds, duration);
    }

    void ClipFadeTrack::AdvanceFade(float seconds) {
        fadeElapsed += seconds;
        if (fadeElapsed >= fadeDuration) {
            fadeDuration = 0.0f;
        }
    }

    void ClipFadeTrack::BeginFade(float fade, FunctionRef<void()> freeze) {
        const float duration = PositiveOrZero(fade);
        if (duration > 0.0f) {
            // Over a fade that runs, what is shown now is kept still: whichever way it goes on from here, nothing jumps
            const bool interrupts = IsFading();
            if (interrupts) {
                freeze();
            } else {
                outgoing = current;
            }
            isFromFrozen = interrupts;
        }
        fadeDuration = duration;
        fadeElapsed = 0.0f;
    }

}  // namespace BECore
