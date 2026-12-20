#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/Billboard.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// One instanced draw: a run of BillboardBatches::Instances() of one texture, blend mode and `lit`
    struct BillboardDraw {
        ITexture* texture = nullptr;  ///< null: white
        BlendMode blend = BlendMode::Alpha;
        bool lit = false;
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
    };

    /**
     * @brief Turns the billboards of a Scene3D into one array of BillboardInstance, far to near across all groups, and the instanced draws over
     * it. Needs no device.
     *
     * Billboards as deep as each other keep the order of their groups and, within one, of its list, so that they do not swap between frames.
     * One whose depth is not a number is left out. Neighbours of one texture, blend mode and `lit` are one draw.
     *
     * Allocates only when it gets more billboards than it has room for.
     */
    class BillboardBatches {
    public:
        /// The depth of a billboard is the distance of its centre from @p eye along @p forward, a unit vector
        void Build(Span<const BillboardGroup> groups, const Vec3& eye, const Vec3& forward);

        /// How many of Instances() are deeper than @p depth: they are its first ones. 0 for a depth that is not a number
        [[nodiscard]] uint32_t CountFartherThan(float depth) const;

        /// In draw order
        [[nodiscard]] Span<const BillboardInstance> Instances() const {
            return {_instances.data(), _instances.size()};
        }
        [[nodiscard]] Span<const BillboardDraw> Draws() const {
            return {_draws.data(), _draws.size()};
        }

    private:
        struct Entry {
            float depth = 0.0f;
            uint32_t group = 0;
            uint32_t index = 0;  ///< in the group
        };

        Vector<Entry> _order;
        Vector<BillboardInstance> _instances;
        Vector<BillboardDraw> _draws;
    };

}  // namespace BECore
