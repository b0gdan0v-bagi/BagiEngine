#include "GltfCollision.h"

#include <BECore/Model/GltfImport.h>

namespace BECore {

    ModelPlacedGeometry CountPlacedGeometry(const ModelData& model) {
        // Per mesh first: any number of nodes may share one with any number of primitives
        Vector<PlacedGeometry> meshes(model.meshes.size());
        for (size_t i = 0; i < model.meshes.size(); ++i) {
            for (const ModelPrimitive& primitive : model.meshes[i].primitives) {
                meshes[i].vertices += primitive.mesh.vertices.size();
                meshes[i].indices += primitive.mesh.indices.size();
            }
        }
        ModelPlacedGeometry result;
        const auto add = [&meshes](PlacedGeometry& total, uint32_t mesh) {
            total.vertices += meshes[mesh].vertices;
            total.indices += meshes[mesh].indices;
        };
        for (const ModelNode& node : model.nodes) {
            if (node.mesh && !node.isLowerLevel) {
                add(result.drawn, *node.mesh);
            }
            if (node.collision) {
                add(result.collision, *node.collision);
                ++result.collisionParts;
            }
        }
        return result;
    }

    std::expected<void, String> ImportGltfCollision(ModelData& model) {
        uint32_t parts = 0;
        for (ModelNode& node : model.nodes) {
            if (!node.mesh || node.isLowerLevel || !node.name.ToStringView().starts_with(kCollisionNodePrefix)) {
                continue;
            }
            if (++parts > kMaxCollisionParts) {
                return std::unexpected(Format("more than {} collision parts (nodes named '{}...')", kMaxCollisionParts, kCollisionNodePrefix));
            }
            node.collision = node.mesh;
            node.mesh.reset();
            node.skin.reset();
            node.lod.reset();
        }
        if (CountPlacedGeometry(model).collision.vertices > kMaxPlacedVertices) {
            return std::unexpected(Format("the collision parts place more than {} vertices", kMaxPlacedVertices));
        }
        return {};
    }

}  // namespace BECore
