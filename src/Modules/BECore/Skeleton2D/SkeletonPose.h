#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The values of one bone that a clip animates (degrees in the engine's 2D space); `inherit` and the tree stay in the data
    struct SkeletonBoneLocal {
        float x = 0.0f;
        float y = 0.0f;
        float rotation = 0.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float shearX = 0.0f;
        float shearY = 0.0f;
    };

    /**
     * @brief Where the bones and slots of one skeleton are at a moment: local values, world maps, slot colours and attachments, draw order.
     *
     * Made over a skeleton that passed `ValidateSkeleton`, which it keeps a pointer to (the data outlives the pose). Every array is sized
     * here, so `ResetToSetup()` and `ComputeWorld()` allocate nothing. Whoever writes the local values (a sampler, a blend) calls
     * `ComputeWorld()` afterwards. The world maps are in the skeleton's own space: a root's parent is the identity, and the placement of the
     * owner is put in front of them by the caller and never stored here (`Skeleton2D/CLAUDE.md`, "The pose").
     */
    class SkeletonPose {
    public:
        explicit SkeletonPose(const SkeletonData& data);

        [[nodiscard]] const SkeletonData& Data() const {
            return *_data;
        }

        /// Copies the setup values of the data: the bone fields, the slot colours and attachments, the draw order 0, 1, 2, ...
        void ResetToSetup();

        /// The world map of every bone from the local values, in one pass over the bones (a parent comes first)
        void ComputeWorld();

        /// One per bone
        [[nodiscard]] Span<SkeletonBoneLocal> Locals() {
            return {_locals.data(), _locals.size()};
        }
        [[nodiscard]] Span<const SkeletonBoneLocal> Locals() const {
            return {_locals.data(), _locals.size()};
        }

        /// One per bone, as `ComputeWorld()` left them
        [[nodiscard]] Span<const Affine2D> World() const {
            return {_world.data(), _world.size()};
        }

        /// One per slot, straight alpha
        [[nodiscard]] Span<Color> SlotColors() {
            return {_slotColors.data(), _slotColors.size()};
        }
        [[nodiscard]] Span<const Color> SlotColors() const {
            return {_slotColors.data(), _slotColors.size()};
        }

        /// One per slot: the name of what the slot shows, empty for nothing
        [[nodiscard]] Span<PoolString> SlotAttachments() {
            return {_slotAttachments.data(), _slotAttachments.size()};
        }
        [[nodiscard]] Span<const PoolString> SlotAttachments() const {
            return {_slotAttachments.data(), _slotAttachments.size()};
        }

        /// The slot index drawn at each position, first is behind; always a permutation of the slots
        [[nodiscard]] Span<uint32_t> DrawOrder() {
            return {_drawOrder.data(), _drawOrder.size()};
        }
        [[nodiscard]] Span<const uint32_t> DrawOrder() const {
            return {_drawOrder.data(), _drawOrder.size()};
        }

    private:
        const SkeletonData* _data;
        Vector<SkeletonBoneLocal> _locals;
        Vector<Affine2D> _world;
        Vector<Color> _slotColors;
        Vector<PoolString> _slotAttachments;
        Vector<uint32_t> _drawOrder;
    };

}  // namespace BECore
