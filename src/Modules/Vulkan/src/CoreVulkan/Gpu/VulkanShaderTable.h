#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <CoreVulkan/VulkanPipelineState.h>
#include <cstdint>

namespace BECore {

    /// The most texture slots a shader may have here: a bound set each (set 1 + slot) after set 0 of the Frame block, and 4 bound sets is what
    /// every device guarantees
    constexpr uint32_t kVulkanMaxTextureSlots = 3;

    static_assert(kMaxShaderTextureSlots <= kVulkanMaxTextureSlots, "a shader with more slots needs more bound sets than a device guarantees");

    /// A shader of the build: its SPIR-V and what it declares. The Frame block is the uniform buffer at set 0, binding 0, the Draw block the
    /// push constants, texture slot n a combined image sampler at set 1 + n, binding 0
    struct VulkanShaderInfo {
        const ShaderInterface* declared = nullptr;
        VulkanShaderStage vertex;
        VulkanShaderStage fragment;  ///< no code for a shader without a fragment stage
    };

    /// The shader @p id of the build, or null when this backend has none of that name
    [[nodiscard]] const VulkanShaderInfo* FindVulkanShader(ShaderId id);

}  // namespace BECore
