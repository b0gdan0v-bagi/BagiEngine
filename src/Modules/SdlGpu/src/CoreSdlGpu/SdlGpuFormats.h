#pragma once

#include <SDL3/SDL_gpu.h>
#include <cstdint>

namespace BECore {

    /// Of the back buffer and of every colour a pipeline draws into: red first, so a read-back needs no swizzle; sRGB, so the shaders and the
    /// clear write linear colours. Textures from pixels have it too: their bytes are sRGB values
    inline constexpr SDL_GPUTextureFormat kSdlGpuColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;

    /// DepthFormat::Depth32Float
    inline constexpr SDL_GPUTextureFormat kSdlGpuDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

    /// The longest side of a texture asked of SDL, which has no query for the limit of a device and in debug mode ends the process on a
    /// texture Metal refuses
    inline constexpr uint32_t kSdlGpuMaxTextureSide = 16384;

}  // namespace BECore
