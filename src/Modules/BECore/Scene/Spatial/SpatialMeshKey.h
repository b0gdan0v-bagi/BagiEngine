#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The geometry of a MeshRendererComponent (`Renderer/Render3D/MeshData.h`)
    CORE_ENUM(MeshShape, uint8_t, Box, RoundedBox, Plane)

    /// What the meshes of a shape are built from: renderers with equal keys draw the same ones. A number the shape does not read is 0, and so is
    /// one that is not finite, which would never equal itself
    struct SpatialMeshKey {
        MeshShape shape = MeshShape::Box;
        Vec3 size;
        float radius = 0.0f;
        uint32_t segments = 0;

        [[nodiscard]] bool operator==(const SpatialMeshKey&) const = default;
    };

}  // namespace BECore
