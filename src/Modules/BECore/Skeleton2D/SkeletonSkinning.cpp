#include "SkeletonSkinning.h"

#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
        constexpr uint32_t kDefaultSkin = 0;

        const SkeletonAttachment* FindInSkin(const SkeletonSkin& skin, uint32_t slot, PoolString name) {
            for (const SkeletonSkinEntry& entry : skin.entries) {
                if (static_cast<uint32_t>(entry.slot) == slot && entry.attachment.name == name) {
                    return &entry.attachment;
                }
            }
            return nullptr;
        }

        /// The corners of the box in the slot bone's space: scaled about the centre, turned, then moved to the centre
        void ComputeRegionCorners(const SkeletonAttachment& region, const Affine2D& boneWorld, Span<Vec2> out) {
            const float halfWidth = region.width * 0.5f;
            const float halfHeight = region.height * 0.5f;
            const float radians = region.rotation * kDegreesToRadians;
            const float cosine = std::cos(radians);
            const float sine = std::sin(radians);
            const Array<Vec2, kRegionVertexCount> corners = {Vec2{-halfWidth, -halfHeight}, Vec2{halfWidth, -halfHeight}, Vec2{halfWidth, halfHeight}, Vec2{-halfWidth, halfHeight}};
            for (uint32_t i = 0; i < kRegionVertexCount; ++i) {
                const float scaledX = corners[i].x * region.scaleX;
                const float scaledY = corners[i].y * region.scaleY;
                const Vec2 inBone{scaledX * cosine - scaledY * sine + region.x, scaledX * sine + scaledY * cosine + region.y};
                out[i] = boneWorld.TransformPoint(inBone);
            }
        }

        void ComputeWeightedVertices(const SkeletonAttachment& mesh, Span<const Affine2D> world, Span<Vec2> out) {
            size_t first = 0;
            for (size_t vertex = 0; vertex < mesh.influenceCounts.size(); ++vertex) {
                const size_t count = static_cast<size_t>(mesh.influenceCounts[vertex]);
                Vec2 sum;
                for (size_t i = first; i < first + count; ++i) {
                    const SkeletonInfluence& influence = mesh.influences[i];
                    sum = sum + world[static_cast<size_t>(influence.bone)].TransformPoint({influence.x, influence.y}) * influence.weight;
                }
                out[vertex] = sum;
                first += count;
            }
        }

    }  // namespace

    const SkeletonAttachment* ResolveAttachment(const SkeletonData& data, Span<const uint32_t> activeSkins, uint32_t slot, PoolString name) {
        if (slot >= data.slots.size() || data.skins.empty()) {
            return nullptr;
        }
        for (size_t i = activeSkins.size(); i > 0; --i) {
            const uint32_t skin = activeSkins[i - 1];
            if (skin != kDefaultSkin && skin < data.skins.size()) {
                if (const SkeletonAttachment* found = FindInSkin(data.skins[skin], slot, name)) {
                    return found;
                }
            }
        }
        return FindInSkin(data.skins[kDefaultSkin], slot, name);
    }

    uint32_t GetAttachmentVertexCount(const SkeletonAttachment& attachment) {
        if (attachment.kind == SkeletonAttachmentKind::Region) {
            return kRegionVertexCount;
        }
        return static_cast<uint32_t>(attachment.uvs.size() / 2);
    }

    bool ComputeAttachmentVertices(const SkeletonData& data, const SkeletonPose& pose, uint32_t slot, const SkeletonAttachment& attachment, Span<Vec2> out) {
        const uint32_t count = GetAttachmentVertexCount(attachment);
        if (out.size() < count) {
            return false;
        }
        const Span<const Affine2D> world = pose.World();
        const Affine2D& slotBone = world[static_cast<size_t>(data.slots[slot].bone)];
        if (attachment.kind == SkeletonAttachmentKind::Region) {
            ComputeRegionCorners(attachment, slotBone, out);
        } else if (attachment.influenceCounts.empty()) {
            for (uint32_t vertex = 0; vertex < count; ++vertex) {
                out[vertex] = slotBone.TransformPoint({attachment.positions[vertex * 2], attachment.positions[vertex * 2 + 1]});
            }
        } else {
            ComputeWeightedVertices(attachment, world, out);
        }
        return true;
    }

}  // namespace BECore
