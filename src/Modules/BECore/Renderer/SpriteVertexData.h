#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/GeometryVertex.h>

namespace BECore {

    /// What a vertex of a draw with a sprite material carries besides its GeometryVertex
    struct SpriteVertexData {
        Vec4 bounds;  ///< the least uv of the primitive the vertex belongs to (x, y), then the largest (z, w): an atlas sprite knows its own part
        Vec4 values;  ///< the per-sprite values; being vertex data, sprites that differ only in them stay one batch
    };

    /// A vertex of a draw with a sprite material as the GPU takes it: `config/shaders/Sprite2D.slangh`
    struct SpriteGpuVertex {
        GeometryVertex vertex;
        SpriteVertexData data;
    };

}  // namespace BECore
