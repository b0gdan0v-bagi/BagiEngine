#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A run of the instances of an InstanceSet that is culled and drawn as a whole
    struct InstanceGroup {
        Aabb bounds;         ///< in the world, holds every instance of the run
        uint32_t first = 0;  ///< in the buffer of the set
        uint32_t count = 0;
        /// 0 to below 1: where a thinned count is rounded up, so that the groups of a set do not all take their next instance at one density
        float phase = 0.0f;
        /// How far, in metres, the wind may move an instance of the run in X and Z for each unit of its factor (MaxWindFactor()): the largest
        /// `bend * h * h` of them, `h` the height above the root. 0: none of them bends
        float sway = 0.0f;
    };

    /**
     * @brief Instances of one static mesh and material that lie in a buffer of the device, written once and drawn in groups.
     *
     * The renderer visits no instance of them: its cost is by the group. A group is one instanced draw of its first
     * `min(count, floor(density * count + phase))` instances, so whoever writes the buffer orders a group for any such prefix to be an even
     * thinning, and what a density draws is drawn at every higher one.
     *
     * A set with a group of a sway above 0 bends in the wind of the scene (InstanceBatches::Bend() on its data), in the picture and in the
     * shadow map. One whose material has a shader of its own casts unbent: that shader does not bend the picture.
     *
     * The InstanceData name no local light (params.w 0, InstanceBatches::MakeData()): a set takes the sun, the ambient or the environment, the
     * shadow and the fog, but no point or spot light. The groups are not sorted by distance, so a material that keeps the list order or is
     * translucent blends in the order of the groups.
     */
    struct InstanceSet {
        Mesh* mesh = nullptr;  ///< not owned; alive during Renderer3D::Render(). A skinned mesh has no pose here and the set is left out
        Material material;
        /// A vertex buffer of InstanceData of the device that draws; not owned, alive during Render()
        IGpuBuffer* instances = nullptr;
        Span<const InstanceGroup> groups{};  ///< not owned; alive and unchanged during Render()
        float density = 1.0f;                ///< the share of each group that is drawn: cut to 0..1, a NaN is 1
        /// A group casts a shadow only when the nearest point of its box is no farther than this from the camera; 0 or less: the set casts none
        float shadowDistance = 0.0f;
    };

}  // namespace BECore
