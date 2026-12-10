#include "WebGlTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    Optional<WebGlTexture::Uploaded> WebGlTexture::Upload(IRenderer& renderer, uint32_t maxSide, const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips, TexelContent content) {
        // Checked here: GL would take the call and raise an error
        if (!rgba || width == 0 || height == 0 || width > maxSide || height > maxSide) {
            LOG_ERROR("WebGL: no texture of {} x {} can be made from these pixels", width, height);
            return {};
        }
        const MipChain chain(rgba, width, height, mips, content);

        Uploaded uploaded;
        uploaded.mipLevels = chain.GetLevelCount();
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

    IntrusivePtr<WebGlTexture> WebGlTexture::Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                    TextureMips mips, TexelContent content) {
        BE_PROFILE_SCOPE("WebGlTexture::Create");
        const Optional<Uploaded> uploaded = Upload(renderer, maxSide, rgba, width, height, mips, content);
        if (!uploaded) {
            return {};
        }
        return New<WebGlTexture>(path, width, height, uploaded->mipLevels, objects, uploaded->handles);
    }

    bool WebGlTexture::Remake(IRenderer& renderer, uint32_t maxSide, const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        BE_PROFILE_SCOPE("WebGlTexture::Remake");
        if (!_handles) {
            return false;
        }
        // Only a file texture is made again, and a file holds colours
        const Optional<Uploaded> uploaded = Upload(renderer, maxSide, rgba, width, height, mips, TexelContent::Color);
        if (!uploaded) {
            return false;
        }
        _handles->Adopt(uploaded->handles);
        _width = width;
        _height = height;
        _mipLevels = uploaded->mipLevels;
        return true;
    }

    uint64_t WebGlTexture::GetMemoryUsage() const {
        return _handles ? MipChain::ChainBytes(_width, _height, _mipLevels) : 0;
    }

    PoolString WebGlTexture::GetTypeName() const {
        return "WebGlTexture"_intern;
    }

}  // namespace BECore
