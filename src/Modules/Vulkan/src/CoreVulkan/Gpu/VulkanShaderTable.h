#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Containers.h>
#include <CoreVulkan/VulkanPipelineState.h>
#include <cstdint>

namespace BECore {

    /// The most texture slots a shader may have here: a bound set each (set 1 + slot) after set 0 of the Frame block, and 4 bound sets is what
    /// every device guarantees
    constexpr uint32_t kVulkanMaxTextureSlots = 3;

    /// A shader of the build and the interface it declares, which a PipelineDesc has to match
    struct VulkanShaderInfo {
        VulkanShaderStage vertex;
        VulkanShaderStage fragment;            ///< no code: a shader of a depth-only pipeline, and of no other
        uint32_t frameConstantsSize = 0;       ///< the uniform block at set 0, binding 0; 0 for none
        uint32_t drawConstantsSize = 0;        ///< the push constant block; 0 for none
        Span<const uint32_t> vertexLocations;  ///< the vertex inputs the shader reads
        uint32_t textureSlots = 0;             ///< combined image samplers at set 1 + slot, binding 0, read by the fragment stage
    };

    /// The shader @p id of the build, or null when this backend has none of that name
    [[nodiscard]] const VulkanShaderInfo* FindVulkanShader(ShaderId id);

}  // namespace BECore
