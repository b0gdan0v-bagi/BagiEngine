#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <CoreSdlGpu/SdlGpuDriver.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUShader;

namespace BECore {

    CORE_ENUM(SdlGpuShaderStage, uint8_t, Vertex, Fragment)

    /// One stage of a shader of the build in the form a driver takes, with the resources SDL_CreateGPUShader() is told of
    struct SdlGpuShaderCode {
        Span<const uint8_t> code;  ///< Metal source (without a closing zero in the size) or SPIR-V
        const char* entryPoint = "";
        uint32_t samplers = 0;
        uint32_t uniformBuffers = 0;  ///< uniform slots from 0, numbered as ConstantsSlot
        uint32_t storageBuffers = 0;  ///< read-only ones
    };

    struct SdlGpuShader {
        const ShaderInterface* declared = nullptr;
        SdlGpuShaderCode vertex;
        SdlGpuShaderCode fragment;  ///< an empty stage of this module's own where the shader declares none
    };

    /// The shader @p id of the build in the form of @p driver. Nothing when the build has no shader of that name, or no form for the driver
    /// (Metal source is built on Apple only)
    [[nodiscard]] Optional<SdlGpuShader> FindSdlGpuShader(ShaderId id, SdlGpuDriver driver);

    /// The SDL_GPUShaderFormat of the code @p driver takes
    [[nodiscard]] uint32_t SdlGpuShaderFormatOf(SdlGpuDriver driver);

    /// Makes the SDL shader of @p code on @p device, which runs on @p driver. Null when SDL refuses it (SDL_GetError()). The caller releases it
    [[nodiscard]] SDL_GPUShader* CreateSdlGpuShader(SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuShaderStage stage, const SdlGpuShaderCode& code);

}  // namespace BECore
