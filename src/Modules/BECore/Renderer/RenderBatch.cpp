#include "RenderBatch.h"

#include <BECore/Renderer/Material/MaterialResource.h>

namespace BECore {

    RenderBatch::RenderBatch() = default;
    RenderBatch::~RenderBatch() = default;
    RenderBatch::RenderBatch(const RenderBatch&) = default;
    RenderBatch::RenderBatch(RenderBatch&&) noexcept = default;
    RenderBatch& RenderBatch::operator=(const RenderBatch&) = default;
    RenderBatch& RenderBatch::operator=(RenderBatch&&) noexcept = default;

    void RenderBatch::AddMaterialData(size_t first, const Vec4& values) {
        if (!material || first >= vertices.size()) {
            return;
        }
        Vec4 bounds{vertices[first].u, vertices[first].v, vertices[first].u, vertices[first].v};
        for (size_t i = first + 1; i < vertices.size(); ++i) {
            bounds.x = std::min(bounds.x, vertices[i].u);
            bounds.y = std::min(bounds.y, vertices[i].v);
            bounds.z = std::max(bounds.z, vertices[i].u);
            bounds.w = std::max(bounds.w, vertices[i].v);
        }
        data.resize(vertices.size(), SpriteVertexData{bounds, values});
    }

    void RenderBatch::Reset() {
        texture.Reset();
        material.Reset();
        vertices.clear();
        data.clear();
        indices.clear();
        quads = 0;
    }

}  // namespace BECore
