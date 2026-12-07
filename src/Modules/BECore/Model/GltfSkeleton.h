#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Model/GltfAccessor.h>
#include <BECore/Model/ModelData.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief Appends the nodes and the skins of @p document to @p model, whose meshes are read already (a node names one).
     *
     * The nodes come out parents first, so an index of the file does not name the same node of the model: the answer maps the one to the other,
     * for what else of the file names a node.
     */
    [[nodiscard]] std::expected<Vector<uint32_t>, String> ImportGltfSkeleton(JsonView document, const GltfBuffers& buffers, ModelData& model);

}  // namespace BECore
