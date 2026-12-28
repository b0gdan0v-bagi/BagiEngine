#include "WebGlTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        // GL would take such a call and raise an error
        bool CanTake(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t maxSide) {
            if (const GpuValidation valid = ValidateTexturePixels(pixels, width, height, maxSide); !valid) {
                LOG_ERROR("WebGL: {}", valid.error());
                return false;
            }
            return true;
        }

    }  // namespace

    Optional<WebGlTexture::Uploaded> WebGlTexture::Upload(IRenderer& renderer, uint32_t maxSide, const uint8_t* rgba, const MipChain& chain, TexelContent content) {
        const uint32_t width = chain.GetWidth(0);
        const uint32_t height = chain.GetHeight(0);
        if (!CanTake(rgba, width, height, maxSide)) {
            return {};
        }

        Uploaded uploaded;
        uploaded.width = width;
        uploaded.height = height;
        uploaded.mipLevels = chain.GetLevelCount();
        uploaded.memoryUsage = MipChain::ChainBytes(width, height, chain.GetLevelCount());
        uploaded.handles.texture = CreateWebGlTexture(content == TexelContent::Data ? GL_RGBA8 : GL_SRGB8_ALPHA8, width, height, chain.GetLevelCount());
        if (uploaded.handles.texture == 0) {
            LOG_ERROR("WebGL: a texture of {} x {} could not be made", width, height);
            return {};
        }
        for (uint32_t level = 0; level < chain.GetLevelCount(); ++level) {
            const uint8_t* pixels = level == 0 ? rgba : chain.GetLevel(level).data();
            glTexSubImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), 0, 0, static_cast<GLsizei>(chain.GetWidth(level)), static_cast<GLsizei>(chain.GetHeight(level)), GL_RGBA, GL_UNSIGNED_BYTE,
                            pixels);
            renderer.CountTextureUpload(chain.GetWidth(level), chain.GetHeight(level));
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        return uploaded;
    }

    Optional<WebGlTexture::Uploaded> WebGlTexture::Upload(IRenderer& renderer, uint32_t maxSide, const BlockImage& blocks) {
        if (!CanTake(blocks.blocks.data(), blocks.width, blocks.height, maxSide)) {
            return {};
        }
        if (const std::expected<void, String> valid = ValidateBlockImage(blocks); !valid) {
            LOG_ERROR("WebGL: {}", valid.error());
            return {};
        }

        const uint32_t format = WebGlBlockFormat(blocks.format);
        Uploaded uploaded;
        uploaded.width = blocks.width;
        uploaded.height = blocks.height;
        uploaded.mipLevels = blocks.levelCount;
        uploaded.memoryUsage = blocks.blocks.size();
        uploaded.handles.texture = CreateWebGlTexture(format, blocks.width, blocks.height, blocks.levelCount);
        if (uploaded.handles.texture == 0) {
            LOG_ERROR("WebGL: a texture of {} x {} could not be made", blocks.width, blocks.height);
            return {};
        }
        for (uint32_t level = 0; level < blocks.levelCount; ++level) {
            const uint32_t width = MipChain::LevelSide(blocks.width, level);
            const uint32_t height = MipChain::LevelSide(blocks.height, level);
            const Span<const uint8_t> data = blocks.GetLevel(level);
            glCompressedTexSubImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), 0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), format, static_cast<GLsizei>(data.size()),
                                      data.data());
            BlockImage::CountLevelUpload(renderer, width, height);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        return uploaded;
    }

    Optional<WebGlTexture::Uploaded> WebGlTexture::Upload(IRenderer& renderer, uint32_t maxSide, const HdrImage& image) {
        if (const std::expected<void, String> valid = ValidateHdrImage(image); !valid) {
            LOG_ERROR("WebGL: the HDR image is refused: {}", valid.error());
            return {};
        }
        if (image.width > maxSide || image.height > maxSide) {
            LOG_ERROR("WebGL: no texture of {} x {} can be made (the limit is {})", image.width, image.height, maxSide);
            return {};
        }

        Uploaded uploaded;
        uploaded.width = image.width;
        uploaded.height = image.height;
        uploaded.mipLevels = image.levelCount;
        uploaded.memoryUsage = image.texels.size_bytes();
        uploaded.handles.texture = CreateWebGlTexture(GL_RGBA16F, image.width, image.height, image.levelCount);
        if (uploaded.handles.texture == 0) {
            LOG_ERROR("WebGL: a texture of {} x {} could not be made", image.width, image.height);
            return {};
        }
        size_t offset = 0;  // in half floats
        for (uint32_t level = 0; level < image.levelCount; ++level) {
            const uint32_t width = HdrImageLevelSide(image.width, level);
            const uint32_t height = HdrImageLevelSide(image.height, level);
            glTexSubImage2D(GL_TEXTURE_2D, static_cast<GLint>(level), 0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), GL_RGBA, GL_HALF_FLOAT, image.texels.data() + offset);
            renderer.CountTextureUpload(width, height, kHdrImageTexelBytes);
            offset += static_cast<size_t>(width) * height * kHdrImageComponents;
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        return uploaded;
    }

    IntrusivePtr<WebGlTexture> WebGlTexture::Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const HdrImage& image) {
        BE_PROFILE_SCOPE("WebGlTexture::CreateHdr");
        return Wrap(path, objects, Upload(renderer, maxSide, image));
    }

    IntrusivePtr<WebGlTexture> WebGlTexture::Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                    TextureMips mips, TexelContent content) {
        // Before the chain is built from them
        if (!CanTake(rgba, width, height, maxSide)) {
            return {};
        }
        return Create(renderer, objects, maxSide, path, rgba, MipChain(rgba, width, height, mips, content), content);
    }

    IntrusivePtr<WebGlTexture> WebGlTexture::Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const uint8_t* rgba, const MipChain& chain, TexelContent content) {
        BE_PROFILE_SCOPE("WebGlTexture::Create");
        return Wrap(path, objects, Upload(renderer, maxSide, rgba, chain, content));
    }

    IntrusivePtr<WebGlTexture> WebGlTexture::Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const BlockImage& blocks) {
        BE_PROFILE_SCOPE("WebGlTexture::Create");
        return Wrap(path, objects, Upload(renderer, maxSide, blocks));
    }

    IntrusivePtr<WebGlTexture> WebGlTexture::Wrap(PoolString path, WebGlObjects& objects, const Optional<Uploaded>& uploaded) {
        if (!uploaded) {
            return {};
        }
        return New<WebGlTexture>(path, uploaded->width, uploaded->height, uploaded->mipLevels, uploaded->memoryUsage, objects, uploaded->handles);
    }

    bool WebGlTexture::Remake(IRenderer& renderer, uint32_t maxSide, const uint8_t* rgba, const MipChain& chain) {
        BE_PROFILE_SCOPE("WebGlTexture::Remake");
        // Only a file texture is made again, and a file holds colours
        return _handles && Take(Upload(renderer, maxSide, rgba, chain, TexelContent::Color));
    }

    bool WebGlTexture::Remake(IRenderer& renderer, uint32_t maxSide, const BlockImage& blocks) {
        BE_PROFILE_SCOPE("WebGlTexture::Remake");
        return _handles && Take(Upload(renderer, maxSide, blocks));
    }

    bool WebGlTexture::Take(const Optional<Uploaded>& uploaded) {
        if (!uploaded) {
            return false;
        }
        _handles->Adopt(uploaded->handles);
        _width = uploaded->width;
        _height = uploaded->height;
        _mipLevels = uploaded->mipLevels;
        _memoryUsage = uploaded->memoryUsage;
        return true;
    }

    bool WebGlTexture::TakeContent(ITexture& fresh) {
        auto* other = dynamic_cast<WebGlTexture*>(&fresh);
        if (!other || !other->_handles || !other->_handles->GetOwner()) {
            return false;
        }
        // A failed texture owns no names: it gets empty ones of the same owner to trade, and @p fresh ends up failed
        const bool failed = !_handles;
        if (failed) {
            _handles.emplace(*other->_handles->GetOwner(), WebGlHandles{});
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

    PoolString WebGlTexture::GetTypeName() const {
        return "WebGlTexture"_intern;
    }

}  // namespace BECore
