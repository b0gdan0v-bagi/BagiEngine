#pragma once

#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <SDL3/SDL_gpu.h>
#include <cstdint>

namespace BECore {

    /// Of the back buffer and of every colour a pipeline draws into: red first, so a read-back needs no swizzle; sRGB, so the shaders and the
    /// clear write linear colours. Textures from pixels have it too: their bytes are sRGB values
    inline constexpr SDL_GPUTextureFormat kSdlGpuColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;

    /// ColorFormat::Rgba16Float: half floats that a pass draws unclamped, a shader samples with linear filtering and a pipeline blends
    inline constexpr SDL_GPUTextureFormat kSdlGpuFloatColorFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

    /// The SDL format of the colour attachment @p format names
    [[nodiscard]] inline SDL_GPUTextureFormat ToSdlGpuColorFormat(ColorFormat format) {
        return format == ColorFormat::Rgba16Float ? kSdlGpuFloatColorFormat : kSdlGpuColorFormat;
    }

    /// The SDL format of @p format, sRGB as every block texture is colour; none for one SDL's API has no format of
    [[nodiscard]] inline Optional<SDL_GPUTextureFormat> ToSdlGpuBlockFormat(TextureBlockFormat format) {
        switch (format) {
            case TextureBlockFormat::Astc4x4:
                return SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM_SRGB;
            case TextureBlockFormat::Bc7:
                return SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB;
            case TextureBlockFormat::Etc2Rgba8:
                break;
        }
        return std::nullopt;
    }

    /// The blending of @p blend, as the Vulkan backend's: the alpha is the "over" operator for Alpha and stays the target's for Add and
    /// Multiply
    [[nodiscard]] inline SDL_GPUColorTargetBlendState MakeSdlGpuBlendState(BlendMode blend) {
        SDL_GPUColorTargetBlendState state{};
        state.enable_blend = true;
        state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        switch (blend) {
            case BlendMode::Alpha:
                state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                break;
            case BlendMode::Add:
                state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                break;
            case BlendMode::Multiply:
                state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR;
                state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                break;
        }
        return state;
    }

    /// DepthFormat::Depth32Float
    inline constexpr SDL_GPUTextureFormat kSdlGpuDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

    /// The longest side of a texture asked of SDL, which has no query for the limit of a device and in debug mode ends the process on a
    /// texture Metal refuses
    inline constexpr uint32_t kSdlGpuMaxTextureSide = 16384;

}  // namespace BECore
