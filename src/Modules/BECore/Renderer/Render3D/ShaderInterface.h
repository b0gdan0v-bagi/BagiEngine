#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The most texture slots a shader of the build declares
    constexpr uint32_t kMaxShaderTextureSlots = 3;

    /// What a shader of the build declares, whatever backend compiled it: what a PipelineDesc has to match, and what a backend needs to know
    /// of the code it embeds
    struct ShaderInterface {
        uint32_t frameConstantsSize = 0;       ///< bytes of ConstantsSlot::Frame, 0 for none
        uint32_t drawConstantsSize = 0;        ///< bytes of ConstantsSlot::Draw, 0 for none
        Span<const uint32_t> vertexLocations;  ///< the vertex inputs the shader reads
        uint32_t textureSlots = 0;             ///< textures the fragment stage reads, in slots from 0 without a gap
        bool fragmentStage = true;             ///< false: a shader of a depth-only pipeline, and of no other
        uint32_t storageStride = 0;            ///< bytes of an element of the storage block the vertex stage reads, 0 for none
    };

    /// The interface of the shader @p id, or null when the build has no shader of that name
    [[nodiscard]] const ShaderInterface* FindShaderInterface(ShaderId id);

}  // namespace BECore
