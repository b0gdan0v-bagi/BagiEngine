#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Model/GltfAccessor.h>
#include <BECore/Model/ModelData.h>
#include <expected>

namespace BECore {

    /// Appends the meshes of @p document to @p model, whose materials are read already (a primitive names one)
    [[nodiscard]] std::expected<void, String> ImportGltfMeshes(JsonView document, const GltfBuffers& buffers, ModelData& model);

}  // namespace BECore
