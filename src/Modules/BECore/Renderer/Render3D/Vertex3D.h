#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <type_traits>

namespace BECore {

    /**
     * @brief Marks the foot of a wall that takes the shadow of the vertex above it
     *
     * The one exception to a unit normal: a normal at least this long is the foot of such a wall (MakeTerrainChunk), and what its length has beyond
     * this is the way up to that vertex, in the model's space. The lit vertex stage reads it (`Lit3D.slang`). No authored normal comes near it
     */
    constexpr float kWallFootNormalLength = 16.0f;

    /// One vertex of a 3D mesh. The attribute locations below are what the vertex shader declares (the lit shader of the build).
    struct Vertex3D {
        Vec3 position;
        Vec3 normal;  ///< unit, in the model's space, but for a wall's foot (kWallFootNormalLength)
        Vec2 uv;      ///< (0, 0) is the top left of the texture
    };

    static_assert(std::is_standard_layout_v<Vertex3D> && sizeof(Vertex3D) == 8 * sizeof(float), "Vertex3D goes to the GPU as it is: eight tightly packed floats");

    constexpr uint32_t kVertex3DPositionLocation = 0;
    constexpr uint32_t kVertex3DNormalLocation = 1;
    constexpr uint32_t kVertex3DUvLocation = 2;

    /// The vertex buffer layout of Vertex3D
    [[nodiscard]] inline VertexLayout MakeVertex3DLayout() {
        VertexLayout layout;
        layout.stride = sizeof(Vertex3D);
        layout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
        layout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(Vertex3D, normal));
        layout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, offsetof(Vertex3D, uv));
        return layout;
    }

    /// A vertex of a skinned mesh: a Vertex3D at rest, in the space of the mesh, and the four joints that move it
    struct SkinnedVertex3D {
        Vec3 position;
        Vec3 normal;
        Vec2 uv;
        Array<uint8_t, 4> joints{};  ///< into the joint matrices of the instance
        Vec4 weights{};              ///< one per joint above, summing to 1
    };

    static_assert(std::is_standard_layout_v<SkinnedVertex3D> && sizeof(SkinnedVertex3D) == 12 * sizeof(float) + 4, "SkinnedVertex3D goes to the GPU as it is");

    // Behind the locations of InstanceData, which a skinned pipeline reads too
    constexpr uint32_t kVertex3DJointsLocation = 10;
    constexpr uint32_t kVertex3DWeightsLocation = 11;

    /// The vertex buffer layout of SkinnedVertex3D
    [[nodiscard]] inline VertexLayout MakeSkinnedVertex3DLayout() {
        VertexLayout layout;
        layout.stride = sizeof(SkinnedVertex3D);
        layout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(SkinnedVertex3D, position));
        layout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(SkinnedVertex3D, normal));
        layout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, offsetof(SkinnedVertex3D, uv));
        layout.AddAttribute(kVertex3DJointsLocation, VertexFormat::Uint8x4, offsetof(SkinnedVertex3D, joints));
        layout.AddAttribute(kVertex3DWeightsLocation, VertexFormat::Float4, offsetof(SkinnedVertex3D, weights));
        return layout;
    }

}  // namespace BECore
