#include "SdlGpuTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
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

        // The levels lie in the transfer buffer one after another. Rows of 0 pack by the region, in blocks: SDL's Vulkan driver takes no row of
        // fewer texels than a block, which a level smaller than one would name
        bool UploadBlocks(SDL_GPUDevice& device, SDL_GPUTexture& texture, const BlockImage& blocks) {
            if (blocks.blocks.size() > UINT32_MAX) {
                return false;
            }
            return UploadToSdlGpu(
                device, static_cast<uint32_t>(blocks.blocks.size()), [&blocks](Span<std::byte> staging) { std::memcpy(staging.data(), blocks.blocks.data(), blocks.blocks.size()); },
                [&texture, &blocks](SDL_GPUCopyPass& pass, SDL_GPUTransferBuffer& source) {
                    for (uint32_t level = 0; level < blocks.levelCount; ++level) {
                        SDL_GPUTextureTransferInfo from{};
                        from.transfer_buffer = &source;
                        from.offset = static_cast<Uint32>(BlockImage::ChainBytes(blocks.width, blocks.height, level));
                        SDL_GPUTextureRegion to{};
                        to.texture = &texture;
                        to.mip_level = level;
                        to.w = MipChain::LevelSide(blocks.width, level);
                        to.h = MipChain::LevelSide(blocks.height, level);
                        to.d = 1;
                        SDL_UploadToGPUTexture(&pass, &from, &to, false);
                    }
                });
        }

        // The levels lie in the transfer buffer one after another, as HdrImage packs them
        bool UploadHdrLevels(SDL_GPUDevice& device, SDL_GPUTexture& texture, const HdrImage& image) {
            const uint64_t bytes = image.texels.size_bytes();
            if (bytes > UINT32_MAX) {
                return false;
            }
            return UploadToSdlGpu(
                device, static_cast<uint32_t>(bytes), [&image](Span<std::byte> staging) { std::memcpy(staging.data(), image.texels.data(), image.texels.size_bytes()); },
                [&texture, &image](SDL_GPUCopyPass& pass, SDL_GPUTransferBuffer& source) {
                    uint64_t offset = 0;
                    for (uint32_t level = 0; level < image.levelCount; ++level) {
                        const uint32_t width = HdrImageLevelSide(image.width, level);
                        const uint32_t height = HdrImageLevelSide(image.height, level);
                        SDL_GPUTextureTransferInfo from{};
                        from.transfer_buffer = &source;
                        from.offset = static_cast<Uint32>(offset);
                        from.pixels_per_row = width;
                        from.rows_per_layer = height;
                        SDL_GPUTextureRegion to{};
                        to.texture = &texture;
                        to.mip_level = level;
                        to.w = width;
                        to.h = height;
                        to.d = 1;
                        SDL_UploadToGPUTexture(&pass, &from, &to, false);
                        offset += static_cast<uint64_t>(width) * height * kHdrImageTexelBytes;
                    }
                });
        }

        // A colour target too where the driver is Vulkan and the format allows it: without that Intel's driver shows some mip levels wrong
        // (VulkanDevice::GetSampledImageExtraUsage()). SDL 3.2 does not say whose device it is, so every Vulkan device gets it
        SDL_GPUTextureUsageFlags SampledTextureUsage(SDL_GPUDevice& device, SDL_GPUTextureFormat format) {
            constexpr SDL_GPUTextureUsageFlags kWithTarget = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            const bool isVulkan = StringView{SDL_GetGPUDeviceDriver(&device)} == SdlGpuRendererBackend::DriverName(SdlGpuDriver::Vulkan);
            return isVulkan && SDL_GPUTextureSupportsFormat(&device, format, SDL_GPU_TEXTURETYPE_2D, kWithTarget) ? kWithTarget : SDL_GPU_TEXTUREUSAGE_SAMPLER;
        }

        // A sampled texture whose levels @p upload puts in; without a texture (logged) when SDL fails
        SdlGpuHandles MakeSampledTexture(SDL_GPUDevice& device, SDL_GPUTextureFormat format, uint32_t width, uint32_t height, uint32_t mipLevels, FunctionRef<bool(SDL_GPUTexture&)> upload) {
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = format;
            info.usage = SampledTextureUsage(device, format);
            info.width = width;
            info.height = height;
            info.layer_count_or_depth = 1;
            info.num_levels = mipLevels;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            SdlGpuHandles handles;
            handles.texture = SDL_CreateGPUTexture(&device, &info);
            if (!handles.texture || !upload(*handles.texture)) {
                LOG_ERROR("SDL GPU: a texture of {} x {} could not be made: {}", width, height, SDL_GetError());
                handles.Release(device);
                return {};
            }
            return handles;
        }

        bool CanTake(const uint8_t* pixels, uint32_t width, uint32_t height) {
            if (const GpuValidation valid = ValidateTexturePixels(pixels, width, height, kSdlGpuMaxTextureSide); !valid) {
                LOG_ERROR("SDL GPU: {}", valid.error());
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

        const SDL_GPUTextureFormat format = content == TexelContent::Data ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : kSdlGpuColorFormat;
        const SdlGpuHandles handles =
            MakeSampledTexture(device, format, width, height, chain.GetLevelCount(), [&device, rgba, &chain](SDL_GPUTexture& target) { return UploadLevels(device, target, rgba, chain); });
        if (!handles.texture) {
            return {};
        }
        for (uint32_t level = 0; level < chain.GetLevelCount(); ++level) {
            renderer.CountTextureUpload(chain.GetWidth(level), chain.GetHeight(level));
        }
        return New<SdlGpuTexture>(path, width, height, chain.GetLevelCount(), MipChain::ChainBytes(width, height, chain.GetLevelCount()), objects, handles);
    }

    IntrusivePtr<SdlGpuTexture> SdlGpuTexture::Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const BlockImage& blocks) {
        BE_PROFILE_SCOPE("SdlGpuTexture::Create");
        const Optional<SDL_GPUTextureFormat> format = ToSdlGpuBlockFormat(blocks.format);
        if (!format) {
            LOG_ERROR("SDL GPU: no texture format for blocks of {}", EnumUtils<TextureBlockFormat>::ToString(blocks.format));
            return {};
        }
        if (!CanTake(blocks.blocks.data(), blocks.width, blocks.height)) {
            return {};
        }
        if (const std::expected<void, String> valid = ValidateBlockImage(blocks); !valid) {
            LOG_ERROR("SDL GPU: {}", valid.error());
            return {};
        }
        const SdlGpuHandles handles =
            MakeSampledTexture(device, *format, blocks.width, blocks.height, blocks.levelCount, [&device, &blocks](SDL_GPUTexture& target) { return UploadBlocks(device, target, blocks); });
        if (!handles.texture) {
            return {};
        }
        for (uint32_t level = 0; level < blocks.levelCount; ++level) {
            BlockImage::CountLevelUpload(renderer, MipChain::LevelSide(blocks.width, level), MipChain::LevelSide(blocks.height, level));
        }
        return New<SdlGpuTexture>(path, blocks.width, blocks.height, blocks.levelCount, blocks.blocks.size(), objects, handles);
    }

    IntrusivePtr<SdlGpuTexture> SdlGpuTexture::Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const HdrImage& image) {
        BE_PROFILE_SCOPE("SdlGpuTexture::CreateHdr");
        if (const std::expected<void, String> valid = ValidateHdrImage(image); !valid) {
            LOG_ERROR("SDL GPU: the HDR image is refused: {}", valid.error());
            return {};
        }
        if (image.width > kSdlGpuMaxTextureSide || image.height > kSdlGpuMaxTextureSide) {
            LOG_ERROR("SDL GPU: no texture of {} x {} can be made (the limit is {})", image.width, image.height, kSdlGpuMaxTextureSide);
            return {};
        }
        // SDL asserts on a format the device lacks, so it is asked first
        if (!SDL_GPUTextureSupportsFormat(&device, kSdlGpuFloatColorFormat, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
            LOG_ERROR("SDL GPU: the device does not sample R16G16B16A16_FLOAT textures");
            return {};
        }
        const SdlGpuHandles handles = MakeSampledTexture(device, kSdlGpuFloatColorFormat, image.width, image.height, image.levelCount,
                                                         [&device, &image](SDL_GPUTexture& target) { return UploadHdrLevels(device, target, image); });
        if (!handles.texture) {
            return {};
        }
        for (uint32_t level = 0; level < image.levelCount; ++level) {
            renderer.CountTextureUpload(HdrImageLevelSide(image.width, level), HdrImageLevelSide(image.height, level), kHdrImageTexelBytes);
        }
        return New<SdlGpuTexture>(path, image.width, image.height, image.levelCount, image.texels.size_bytes(), objects, handles);
    }

    bool SdlGpuTexture::TakeContent(ITexture& fresh) {
        auto* other = dynamic_cast<SdlGpuTexture*>(&fresh);
        if (!other || !other->_handles || !other->_handles->GetOwner()) {
            return false;
        }
        // A failed texture owns no handles: it gets empty ones of the same owner to trade, and @p fresh ends up failed
        const bool failed = !_handles;
        if (failed) {
            _handles.emplace(*other->_handles->GetOwner(), SdlGpuHandles{});
        }
        if (!_handles->SwapHandles(*other->_handles)) {
            return false;
        }
        if (failed) {
            other->_handles.reset();
        }
        std::swap(_width, other->_width);
        std::swap(_height, other->_height);
        std::swap(_mipLevels, other->_mipLevels);
        std::swap(_memoryUsage, other->_memoryUsage);
        return true;
    }

    PoolString SdlGpuTexture::GetTypeName() const {
        return "SdlGpuTexture"_intern;
    }

}  // namespace BECore
