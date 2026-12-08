#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Model/GltfAccessor.h>
#include <BECore/Model/ModelData.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Appends the animations of @p document to @p model, whose nodes are read already; @p nodeOfFile is where each node of the file went
    [[nodiscard]] std::expected<void, String> ImportGltfAnimations(JsonView document, const GltfBuffers& buffers, Span<const uint32_t> nodeOfFile, ModelData& model);

}  // namespace BECore
