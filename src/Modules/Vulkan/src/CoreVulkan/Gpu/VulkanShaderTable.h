#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>
#include <CoreVulkan/VulkanPipelineState.h>
#include <cstdint>

namespace BECore {

    /// The most numbered texture slots a shader may have here: a bound set each (set 1 + slot) after set 0. A device guarantees 4 bound sets only,
    /// so a pipeline of more than 3 of them needs a device that has more (`VulkanTextureSlotsFit()`). The screen texture is in set 0 and costs none
    constexpr uint32_t kVulkanMaxTextureSlots = 7;

    static_assert(kMaxNumberedTextureSlots <= kVulkanMaxTextureSlots, "a shader with more slots needs more bound sets than the layouts here have");

    /// A shader of the library: its SPIR-V and what it declares. The Frame block is the uniform buffer at set 0, binding 0, the Draw block the
    /// push constants, numbered texture slot n a combined image sampler at set 1 + n, binding 0, the screen texture one at set 0, binding 2. The code and `declared.vertexLocations` point into the
    /// library: they are valid until it is cleared or refreshed, and no pipeline keeps them beyond its creation
    struct VulkanShaderInfo {
        ShaderInterface declared;
        VulkanShaderStage vertex;
        VulkanShaderStage fragment;  ///< no code for a shader without a fragment stage
    };

    /// The shader @p id of `CoreManager::GetShaderLibrary()` in the `VulkanSpirv` form, compiling it on its first use. Nothing when no layer has a
    /// shader of that name, it does not compile, or its code is not whole 32-bit words
    [[nodiscard]] Optional<VulkanShaderInfo> FindVulkanShader(ShaderId id);

}  // namespace BECore
