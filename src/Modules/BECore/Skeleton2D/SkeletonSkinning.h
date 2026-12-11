#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The vertices of a region, as the corners of its box in the order of `ComputeAttachmentVertices`
    inline constexpr uint32_t kRegionVertexCount = 4;

    /// The uvs of the corners of a region: the unit square, top-left, top-right, bottom-right, bottom-left (a mesh reads its own from the data)
    inline constexpr Array<Vec2, kRegionVertexCount> kRegionUvs = {Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{1.0f, 1.0f}, Vec2{0.0f, 1.0f}};

    /**
     * @brief The attachment named @p name that slot @p slot shows, or null.
     *
     * @param activeSkins skin indices in the order they were put on: the last one that has the entry wins, then the default skin (index 0),
     * which is always the fallback, so an equipment swap is one skin per item over the default. An index out of range is skipped.
     * @return a pointer into @p data, valid while the data is; null for an empty name, a slot out of range or a name no skin has
     */
    [[nodiscard]] const SkeletonAttachment* ResolveAttachment(const SkeletonData& data, Span<const uint32_t> activeSkins, uint32_t slot, PoolString name);

    /// A region has 4 vertices, a mesh as many as its `uvs` say; the attachment is of a validated skeleton
    [[nodiscard]] uint32_t GetAttachmentVertexCount(const SkeletonAttachment& attachment);

    /**
     * @brief Writes the world position of each vertex of @p attachment, which sits on slot @p slot, into @p out.
     *
     * A region gives the corners of its box top-left, top-right, bottom-right, bottom-left (the box is scaled, then turned by `rotation`,
     * about its centre `(x, y)`, all in the slot bone's space) through the world map of the slot's bone. An unweighted mesh gives `positions`
     * through that map. A weighted mesh gives, per vertex, the sum over its influences of `weight` times the influence's point in the world
     * map of its own bone. Writes nothing and allocates nothing.
     *
     * @param pose of @p data, with `ComputeWorld()` done
     * @return false when @p out is smaller than `GetAttachmentVertexCount()`; nothing is written then
     */
    [[nodiscard]] bool ComputeAttachmentVertices(const SkeletonData& data, const SkeletonPose& pose, uint32_t slot, const SkeletonAttachment& attachment, Span<Vec2> out);

}  // namespace BECore
