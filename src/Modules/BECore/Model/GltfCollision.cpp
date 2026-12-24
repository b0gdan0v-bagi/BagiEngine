#include "GltfCollision.h"

namespace BECore {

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
        return {};
    }

}  // namespace BECore
