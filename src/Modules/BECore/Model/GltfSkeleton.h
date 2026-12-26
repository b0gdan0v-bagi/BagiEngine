#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Model/GltfAccessor.h>
#include <BECore/Model/ModelData.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief The node indices of a file, every parent before its children, or why its nodes are no forest.
     *
     * @p parents (as many as @p sources, all empty) gets each node's parent. No recursion: a file may chain any number of nodes.
     */
    [[nodiscard]] std::expected<Vector<uint32_t>, String> OrderGltfNodes(const Vector<JsonView>& sources, Vector<Optional<uint32_t>>& parents);

    /// `translation`, `rotation` (made unit) and `scale` of a node, the defaults of glTF for the absent ones
    [[nodiscard]] std::expected<ModelTransform, String> ReadGltfTransform(JsonView node);

    /**
     * @brief Appends the nodes and the skins of @p document to @p model, whose meshes are read already (a node names one).
     *
     * The nodes come out parents first, so an index of the file does not name the same node of the model: the answer maps the one to the other,
     * for what else of the file names a node.
     */
    [[nodiscard]] std::expected<Vector<uint32_t>, String> ImportGltfSkeleton(JsonView document, const GltfBuffers& buffers, ModelData& model);

}  // namespace BECore
