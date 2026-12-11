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

    /// One stage of a shader in the form a driver takes, with the resources SDL_CreateGPUShader() is told of
    struct SdlGpuShaderCode {
        Span<const uint8_t> code;  ///< Metal source (without a closing zero in the size) or SPIR-V
        const char* entryPoint = "";
        uint32_t samplers = 0;
        uint32_t uniformBuffers = 0;  ///< uniform slots from 0, numbered as ConstantsSlot
        uint32_t storageBuffers = 0;  ///< read-only ones
    };

    struct SdlGpuShader {
        ShaderInterface declared;
        SdlGpuShaderCode vertex;
        SdlGpuShaderCode fragment;  ///< the content shader `EmptyFragment` where the shader declares no fragment stage
    };

    /// The code of the stage @p stage of the library's shader @p id in the form of @p driver, with no resource counts: they are the caller's to say.
    /// Nothing when the library has no such shader or stage. The bytes live in the library, until it is refreshed (`Shader/CLAUDE.md`)
    [[nodiscard]] Optional<SdlGpuShaderCode> FindSdlGpuStage(ShaderId id, SdlGpuDriver driver, SdlGpuShaderStage stage);

    /// The shader @p id of the library in the form of @p driver (Metal source or SDL's SPIR-V). Nothing when no layer has a shader of that name
    /// or it has no code for the driver; the shader is compiled on this first ask when nothing is cooked
    [[nodiscard]] Optional<SdlGpuShader> FindSdlGpuShader(ShaderId id, SdlGpuDriver driver);

    /// The SDL_GPUShaderFormat of the code @p driver takes
    [[nodiscard]] uint32_t SdlGpuShaderFormatOf(SdlGpuDriver driver);

    /// Makes the SDL shader of @p code on @p device, which runs on @p driver. Null when SDL refuses it (SDL_GetError()). The caller releases it
    [[nodiscard]] SDL_GPUShader* CreateSdlGpuShader(SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuShaderStage stage, const SdlGpuShaderCode& code);

}  // namespace BECore
