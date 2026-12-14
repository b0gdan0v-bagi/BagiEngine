#include "SdlGpuTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuUpload.h>

namespace BECore {

    namespace {

        // The levels lie in the transfer buffer one after another, each with its rows packed
        bool UploadLevels(SDL_GPUDevice& device, SDL_GPUTexture& texture, const uint8_t* rgba, const MipChain& chain) {
            const uint32_t width = chain.GetWidth(0);
            const uint32_t height = chain.GetHeight(0);
            const uint64_t bytes = MipChain::ChainBytes(width, height, chain.GetLevelCount());
            if (bytes > UINT32_MAX) {
                return false;
            }
            return UploadToSdlGpu(
                device, static_cast<uint32_t>(bytes),
                [rgba, width, height, &chain](Span<std::byte> staging) {
                    const auto first = static_cast<size_t>(MipChain::ChainBytes(width, height, 1));
                    std::memcpy(staging.data(), rgba, first);
                    const Span<const uint8_t> further = chain.GetPixels();
                    if (!further.empty()) {
                        std::memcpy(staging.data() + first, further.data(), further.size());
                    }
                },
                [&texture, width, height, &chain](SDL_GPUCopyPass& pass, SDL_GPUTransferBuffer& source) {
                    for (uint32_t level = 0; level < chain.GetLevelCount(); ++level) {
                        SDL_GPUTextureTransferInfo from{};
                        from.transfer_buffer = &source;
                        from.offset = static_cast<Uint32>(MipChain::ChainBytes(width, height, level));
                        from.pixels_per_row = chain.GetWidth(level);
                        from.rows_per_layer = chain.GetHeight(level);
                        SDL_GPUTextureRegion to{};
                        to.texture = &texture;
                        to.mip_level = level;
                        to.w = chain.GetWidth(level);
                        to.h = chain.GetHeight(level);
                        to.d = 1;
                        SDL_UploadToGPUTexture(&pass, &from, &to, false);
                    }
                });
        }

        bool CanTake(const uint8_t* rgba, uint32_t width, uint32_t height) {
            if (!rgba || width == 0 || height == 0 || width > kSdlGpuMaxTextureSide || height > kSdlGpuMaxTextureSide) {
                LOG_ERROR("SDL GPU: no texture of {} x {} can be made from these pixels", width, height);
                return false;
            }
            return true;
        }

    }  // namespace

    IntrusivePtr<SdlGpuTexture> SdlGpuTexture::Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                      TextureMips mips, TexelContent content) {
        // Before the chain is built from them
        if (!CanTake(rgba, width, height)) {
            return {};
        }
        return Create(renderer, device, objects, path, rgba, MipChain(rgba, width, height, mips, content), content);
    }

    IntrusivePtr<SdlGpuTexture> SdlGpuTexture::Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const uint8_t* rgba, const MipChain& chain,
                                                      TexelContent content) {
        BE_PROFILE_SCOPE("SdlGpuTexture::Create");
        const uint32_t width = chain.GetWidth(0);
        const uint32_t height = chain.GetHeight(0);
        if (!CanTake(rgba, width, height)) {
            return {};
        }

        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = content == TexelContent::Data ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : kSdlGpuColorFormat;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = chain.GetLevelCount();
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SdlGpuHandles handles;
        handles.texture = SDL_CreateGPUTexture(&device, &info);
        if (!handles.texture || !UploadLevels(device, *handles.texture, rgba, chain)) {
            LOG_ERROR("SDL GPU: a texture of {} x {} could not be made: {}", width, height, SDL_GetError());
            handles.Release(device);
            return {};
        }
        for (uint32_t level = 0; level < chain.GetLevelCount(); ++level) {
            renderer.CountTextureUpload(chain.GetWidth(level), chain.GetHeight(level));
        }
        return New<SdlGpuTexture>(path, width, height, chain.GetLevelCount(), objects, handles);
    }

    uint64_t SdlGpuTexture::GetMemoryUsage() const {
        return _handles ? MipChain::ChainBytes(_width, _height, _mipLevels) : 0;
    }

    PoolString SdlGpuTexture::GetTypeName() const {
        return "SdlGpuTexture"_intern;
    }

}  // namespace BECore
