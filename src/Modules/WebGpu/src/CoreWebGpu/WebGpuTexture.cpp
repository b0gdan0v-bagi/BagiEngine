#include "WebGpuTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>

namespace BECore {

    namespace {

        constexpr WGPUTextureUsage kTextureUsage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;

        // The device would report such a call as an error, later
        bool CanTake(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t maxSide) {
            if (!pixels || width == 0 || height == 0 || width > maxSide || height > maxSide) {
                LOG_ERROR("WebGPU: no texture of {} x {} can be made from these pixels", width, height);
                return false;
            }
            return true;
        }

        WGPUTextureFormat BlockFormat(TextureBlockFormat format) {
            switch (format) {
                case TextureBlockFormat::Astc4x4:
                    return WGPUTextureFormat_ASTC4x4UnormSrgb;
                case TextureBlockFormat::Bc7:
                    return WGPUTextureFormat_BC7RGBAUnormSrgb;
                case TextureBlockFormat::Etc2Rgba8:
                    return WGPUTextureFormat_ETC2RGBA8UnormSrgb;
            }
            return WGPUTextureFormat_Undefined;
        }

        // One level, whole: @p rows rows of @p rowBytes each, texels or blocks, covering @p size texels
        void WriteLevel(WGPUQueue queue, WGPUTexture texture, uint32_t level, const void* data, uint32_t rowBytes, uint32_t rows, const WGPUExtent3D& size) {
            WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            destination.texture = texture;
            destination.mipLevel = level;
            WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
            layout.bytesPerRow = rowBytes;
            layout.rowsPerImage = rows;
            wgpuQueueWriteTexture(queue, &destination, data, static_cast<size_t>(rowBytes) * rows, &layout, &size);
        }

    }  // namespace

    IntrusivePtr<WebGpuTexture> WebGpuTexture::Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips,
                                                      TexelContent content) {
        // Before the chain is built from them
        if (!CanTake(rgba, width, height, context.maxSide)) {
            return {};
        }
        return Create(renderer, context, path, rgba, MipChain(rgba, width, height, mips, content), content);
    }

    IntrusivePtr<WebGpuTexture> WebGpuTexture::Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const uint8_t* rgba, const MipChain& chain, TexelContent content) {
        BE_PROFILE_SCOPE("WebGpuTexture::Create");
        const uint32_t width = chain.GetWidth(0);
        const uint32_t height = chain.GetHeight(0);
        if (!CanTake(rgba, width, height, context.maxSide)) {
            return {};
        }

        const uint32_t levels = chain.GetLevelCount();
        const WGPUTextureFormat format = content == TexelContent::Data ? WGPUTextureFormat_RGBA8Unorm : WGPUTextureFormat_RGBA8UnormSrgb;
        WebGpuImage image = CreateWebGpuImage(context.device, format, width, height, levels, kTextureUsage);
        for (uint32_t level = 0; level < levels; ++level) {
            const uint32_t levelWidth = chain.GetWidth(level);
            const uint32_t levelHeight = chain.GetHeight(level);
            const uint8_t* pixels = level == 0 ? rgba : chain.GetLevel(level).data();
            WriteLevel(context.queue, image.texture.get(), level, pixels, levelWidth * static_cast<uint32_t>(MipChain::kTexelBytes), levelHeight, {levelWidth, levelHeight, 1});
            renderer.CountTextureUpload(levelWidth, levelHeight);
        }
        return New<WebGpuTexture>(path, width, height, levels, MipChain::ChainBytes(width, height, levels), context.resources, std::move(image));
    }

    IntrusivePtr<WebGpuTexture> WebGpuTexture::Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const BlockImage& blocks) {
        BE_PROFILE_SCOPE("WebGpuTexture::Create");
        if (!CanTake(blocks.blocks.data(), blocks.width, blocks.height, context.maxSide)) {
            return {};
        }
        if (blocks.width % BlockImage::kBlockSide != 0 || blocks.height % BlockImage::kBlockSide != 0 || blocks.levelCount == 0 ||
            blocks.levelCount > MipChain::CountLevels(blocks.width, blocks.height, TextureMips::Full()) ||
            blocks.blocks.size() != BlockImage::ChainBytes(blocks.width, blocks.height, blocks.levelCount)) {
            LOG_ERROR("WebGPU: no block texture of {} x {} with {} levels can be made of {} bytes", blocks.width, blocks.height, blocks.levelCount, blocks.blocks.size());
            return {};
        }

        WebGpuImage image = CreateWebGpuImage(context.device, BlockFormat(blocks.format), blocks.width, blocks.height, blocks.levelCount, kTextureUsage);
        for (uint32_t level = 0; level < blocks.levelCount; ++level) {
            const uint32_t width = MipChain::LevelSide(blocks.width, level);
            const uint32_t height = MipChain::LevelSide(blocks.height, level);
            const uint32_t columns = BlockImage::BlocksAlong(width);
            const uint32_t rows = BlockImage::BlocksAlong(height);
            // A level smaller than a block is written as the whole block
            const WGPUExtent3D size{columns * BlockImage::kBlockSide, rows * BlockImage::kBlockSide, 1};
            WriteLevel(context.queue, image.texture.get(), level, blocks.GetLevel(level).data(), columns * static_cast<uint32_t>(BlockImage::kBlockBytes), rows, size);
            BlockImage::CountLevelUpload(renderer, width, height);
        }
        return New<WebGpuTexture>(path, blocks.width, blocks.height, blocks.levelCount, blocks.blocks.size(), context.resources, std::move(image));
    }

    IntrusivePtr<WebGpuTexture> WebGpuTexture::Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const HdrImage& source) {
        BE_PROFILE_SCOPE("WebGpuTexture::CreateHdr");
        if (const std::expected<void, String> valid = ValidateHdrImage(source); !valid) {
            LOG_ERROR("WebGPU: the HDR image is refused: {}", valid.error());
            return {};
        }
        if (source.width > context.maxSide || source.height > context.maxSide) {
            LOG_ERROR("WebGPU: no texture of {} x {} can be made (the limit is {})", source.width, source.height, context.maxSide);
            return {};
        }

        WebGpuImage image = CreateWebGpuImage(context.device, WGPUTextureFormat_RGBA16Float, source.width, source.height, source.levelCount, kTextureUsage);
        size_t offset = 0;  // in half floats
        for (uint32_t level = 0; level < source.levelCount; ++level) {
            const uint32_t width = HdrImageLevelSide(source.width, level);
            const uint32_t height = HdrImageLevelSide(source.height, level);
            WriteLevel(context.queue, image.texture.get(), level, source.texels.data() + offset, width * static_cast<uint32_t>(kHdrImageTexelBytes), height, {width, height, 1});
            renderer.CountTextureUpload(width, height, kHdrImageTexelBytes);
            offset += static_cast<size_t>(width) * height * kHdrImageComponents;
        }
        return New<WebGpuTexture>(path, source.width, source.height, source.levelCount, source.texels.size_bytes(), context.resources, std::move(image));
    }

    bool WebGpuTexture::TakeContent(ITexture& fresh) {
        auto* other = dynamic_cast<WebGpuTexture*>(&fresh);
        if (!other || !other->_image || !other->_image->GetOwner()) {
            return false;
        }
        // A failed texture owns no image: it gets an empty one of the same owner to trade, and @p fresh ends up failed
        const bool failed = !_image;
        if (failed) {
            _image.emplace(*other->_image->GetOwner(), WebGpuImage{});
        }
        if (!_image->SwapImages(*other->_image)) {
            return false;
        }
        if (failed) {
            other->_image.reset();
        }
        std::swap(_width, other->_width);
        std::swap(_height, other->_height);
        std::swap(_mipLevels, other->_mipLevels);
        std::swap(_memoryUsage, other->_memoryUsage);
        return true;
    }

    PoolString WebGpuTexture::GetTypeName() const {
        return "WebGpuTexture"_intern;
    }

}  // namespace BECore
