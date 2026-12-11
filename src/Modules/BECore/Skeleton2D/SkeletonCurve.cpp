#include "SkeletonCurve.h"

#include <cmath>

namespace BECore {

    namespace {

        /// One coordinate of the cubic with end points 0 and 1 and controls @p c1, @p c2
        float Cubic(float c1, float c2, float s) {
            const float inverse = 1.0f - s;
            return 3.0f * inverse * inverse * s * c1 + 3.0f * inverse * s * s * c2 + s * s * s;
        }

        float EvaluateBezier(const SkeletonKey& key, float progress) {
            float low = 0.0f;
            float high = 1.0f;
            for (uint32_t step = 0; step < kBezierSteps; ++step) {
                const float middle = (low + high) * 0.5f;
                if (Cubic(key.cx1, key.cx2, middle) < progress) {
                    low = middle;
                } else {
                    high = middle;
                }
            }
            return Cubic(key.cy1, key.cy2, (low + high) * 0.5f);
        }

        SkeletonKeyValues ValuesOf(const SkeletonKey& key) {
            return {key.v0, key.v1, key.v2, key.v3};
        }

    }  // namespace

    float EvaluateCurve(const SkeletonKey& key, float progress) {
        if (!(progress > 0.0f)) {
            return 0.0f;
        }
        if (progress >= 1.0f) {
            return 1.0f;
        }
        switch (key.curve) {
            case SkeletonCurve::Stepped:
                return 0.0f;
            case SkeletonCurve::Bezier:
                return EvaluateBezier(key, progress);
            case SkeletonCurve::Linear:
            default:
                return progress;
        }
    }

    SkeletonKeyValues SampleKeys(Span<const SkeletonKey> keys, float time) {
        ASSERT(!keys.empty(), "a channel with no keys has no values");
        // The first key after the time: the segment is the one before it
        const auto after = eastl::upper_bound(keys.begin(), keys.end(), time, [](float at, const SkeletonKey& key) { return at < key.time; });
        if (after == keys.begin()) {
            return ValuesOf(keys.front());
        }
        if (after == keys.end()) {
            return ValuesOf(keys.back());
        }
        const SkeletonKey& from = *(after - 1);
        const SkeletonKey& to = *after;
        const float progress = EvaluateCurve(from, (time - from.time) / (to.time - from.time));
        return {std::lerp(from.v0, to.v0, progress), std::lerp(from.v1, to.v1, progress), std::lerp(from.v2, to.v2, progress), std::lerp(from.v3, to.v3, progress)};
    }

}  // namespace BECore
