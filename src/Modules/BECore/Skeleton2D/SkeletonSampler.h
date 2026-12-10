#pragma once

#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief How much a clip's value covers what is below it in each channel of a pose: 0 leaves what is below, 1 replaces it.
     *
     * A track that mixes two clips gives each channel a share between the two, so the part a clip has no timeline for shows what is below.
     * Sized once over a skeleton, like the pose.
     */
    struct SkeletonChannelShares {
        struct Bone {
            float rotate = 0.0f;
            float translate = 0.0f;
            float scale = 0.0f;
            float shear = 0.0f;
        };
        struct Slot {
            float color = 0.0f;
            float attachment = 0.0f;
        };

        explicit SkeletonChannelShares(const SkeletonData& data) : bones(data.bones.size()), slots(data.slots.size()) {}

        /// Every share to 0
        void Clear();

        Vector<Bone> bones;
        Vector<Slot> slots;
        float drawOrder = 0.0f;
    };

    /// What `SampleClip` leaves out and what it reports
    struct SkeletonSampleOptions {
        /// One flag per bone, or empty for all: a timeline of a bone, and of a slot on that bone, is sampled only where its bone is set. The draw order
        /// belongs to no bone, so a mask leaves it out.
        Span<const bool> boneMask;
        /// Set to 1 for each channel the clip has a value for at the time (alpha does not matter), the rest are left as they are; null for no report
        SkeletonChannelShares* shares = nullptr;
    };

    /// The way from @p from to @p to in degrees by the shorter turn (a difference is wrapped to -180..180); @p alpha 1 or more gives @p to itself
    [[nodiscard]] float BlendDegrees(float from, float to, float alpha);

    /**
     * @brief Writes the value of @p clip at @p time into the local values and the slot state of @p pose, @p alpha of the way from what the pose holds.
     *
     * A clip's values are offsets from the setup pose (`Skeleton2D/CLAUDE.md`, "Clips"), so the target of a channel is the setup value plus the
     * offset (times it, for a scale). An alpha of 1 replaces; below it translate, scale, shear and colour mix linearly, rotation by the shorter turn, and
     * the attachment and the draw order, which cannot mix, switch at 0.5. A bone or slot the clip has no timeline for, a channel without keys and, before
     * the first key, the attachment and the draw order are left as they are. An alpha that is not above 0 does nothing. The caller runs `ComputeWorld()`.
     * Allocates nothing.
     *
     * @param pose of @p data, which passed `ValidateSkeleton`
     */
    void SampleClip(const SkeletonData& data, const SkeletonClip& clip, float time, SkeletonPose& pose, float alpha, const SkeletonSampleOptions& options = {});

    /**
     * @brief Moves each channel of @p dst toward the same channel of @p src by its share of @p alphas times @p scale (a channel whose result is 0 stays).
     *
     * The mix of `SampleClip`: rotation by the shorter turn, the attachment and the draw order switch at 0.5. Allocates nothing.
     */
    void BlendPoseInto(SkeletonPose& dst, const SkeletonPose& src, const SkeletonChannelShares& alphas, float scale);

    /**
     * @brief Appends to @p out the indices into `clip.events` of the events in `(fromTime, toTime]`, or `[fromTime, toTime]` with @p includeStart.
     *
     * In time order, events of one time in the order of the file (the file need not be sorted). Nothing else of @p out is touched, and no memory
     * is taken while its capacity holds the result. A looping clip that wrapped asks for the two parts of its step one after the other.
     */
    void CollectClipEvents(const SkeletonClip& clip, float fromTime, float toTime, bool includeStart, Vector<uint32_t>& out);

}  // namespace BECore
