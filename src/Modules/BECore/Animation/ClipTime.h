#pragma once

#include <EASTL/algorithm.h>
#include <cmath>

namespace BECore {

    /// @p value, or 0 for one that is not a positive finite number: a weight, speed or fade time that code did not check
    [[nodiscard]] inline float PositiveOrZero(float value) {
        return value > 0.0f && std::isfinite(value) ? value : 0.0f;
    }

    /// Where a clip of @p duration seconds is at @p time: a looping one wraps, a one-shot holds its ends. A clip with no positive duration is at 0
    [[nodiscard]] inline float LoopedClipTime(double time, float duration, bool loop) {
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

}  // namespace BECore
