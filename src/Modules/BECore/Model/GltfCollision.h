#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A node whose name starts with this is a collision part (Unreal's convention, so a model made for it works as it is)
    inline constexpr StringView kCollisionNodePrefix = "UCX_";

    /// The most collision parts of one model: each becomes a convex shape of its own that contacts are found with, so a hostile file must not name thousands
    inline constexpr uint32_t kMaxCollisionParts = 256;

    /// Vertices and indices counted once per node that places them
    struct PlacedGeometry {
        uint64_t vertices = 0;
        uint64_t indices = 0;
    };

    struct ModelPlacedGeometry {
        PlacedGeometry drawn;      ///< of the nodes with a mesh that are not a lower level of detail
        PlacedGeometry collision;  ///< of the collision parts
        size_t collisionParts = 0;
    };

    /// What copying the geometry of @p model out node by node would make, counted without copying any of it
    [[nodiscard]] ModelPlacedGeometry CountPlacedGeometry(const ModelData& model);

    /**
     * @brief Makes a collision part of every node of @p model that is named as one: its `mesh` becomes its `collision`, and it loses `skin` and `lod`.
     *
     * A node that is a lower level of detail stays as it is: it only stands for its level-0 node. Refuses more than kMaxCollisionParts parts, and parts that place
     * more than kMaxPlacedVertices vertices.
     *
     * Call after the skins and the levels of detail are read, which check and mark the nodes by their `mesh`.
     */
    [[nodiscard]] std::expected<void, String> ImportGltfCollision(ModelData& model);

}  // namespace BECore
