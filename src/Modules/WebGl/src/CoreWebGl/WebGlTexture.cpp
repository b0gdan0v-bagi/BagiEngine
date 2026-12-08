#include "WebGlTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    IntrusivePtr<WebGlTexture> WebGlTexture::Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                    TextureMips mips, TexelContent content) {
        BE_PROFILE_SCOPE("WebGlTexture::Create");
        // Checked here: GL would take the call and raise an error
        if (!rgba || width == 0 || height == 0 || width > maxSide || height > maxSide) {
            LOG_ERROR("WebGL: no texture of {} x {} can be made from these pixels", width, height);
            return {};
        }
        const MipChain chain(rgba, width, height, mips, content);

        WebGlHandles handles;
        handles.texture = CreateWebGlTexture(content == TexelContent::Data ? GL_RGBA8 : GL_SRGB8_ALPHA8, width, height, chain.GetLevelCount());
        if (handles.texture == 0) {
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
        return New<WebGlTexture>(path, width, height, chain.GetLevelCount(), objects, handles);
    }

    uint64_t WebGlTexture::GetMemoryUsage() const {
        return _handles ? MipChain::ChainBytes(_width, _height, _mipLevels) : 0;
    }

    PoolString WebGlTexture::GetTypeName() const {
        return "WebGlTexture"_intern;
    }

}  // namespace BECore
