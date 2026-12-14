#pragma once

#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// Bisection steps that solve the time of a bezier segment; 2^-24 of the segment is below what a float of 0..1 holds
    inline constexpr uint32_t kBezierSteps = 24;

    /// The four values of a key (`SkeletonKey::v0` to `v3`) at some time; the ones a channel does not use are 0
    struct SkeletonKeyValues {
        float v0 = 0.0f;
        float v1 = 0.0f;
        float v2 = 0.0f;
        float v3 = 0.0f;
    };

    /**
     * @brief How far along its values a segment is, given how far along its time it is.
     *
     * @param key the key the segment starts at: its curve and bezier controls decide
     * @param progress 0 to 1 over the segment's time; 0 and 1 give exactly 0 and 1 for every curve
     * @return `Linear`: @p progress; `Stepped`: 0 (the segment holds its first value); `Bezier`: y of the cubic with end points (0, 0) and (1, 1)
     * and controls (`cx1`, `cy1`), (`cx2`, `cy2`) at the s where x(s) is @p progress. x is monotone because the validator keeps the controls'
     * x in 0..1.
     */
    [[nodiscard]] float EvaluateCurve(const SkeletonKey& key, float progress);

    /**
     * @brief The values of a channel at @p time.
     *
     * A segment goes from key `i` to key `i + 1` by the curve of key `i`. Before the first key the first key's values hold, after the last
     * key the last key's, so the end points are exact. The search is a binary one and allocates nothing; nothing is cached, so a seek
     * backward gives the same as playing to there.
     *
     * @param keys not empty, in time order (a validated skeleton)
     */
    [[nodiscard]] SkeletonKeyValues SampleKeys(Span<const SkeletonKey> keys, float time);

}  // namespace BECore
