#include "WebGlRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    IntrusivePtr<WebGlRenderTarget> WebGlRenderTarget::Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("WebGlRenderTarget::Create");
        if (width == 0 || height == 0 || width > maxSide || height > maxSide) {
            LOG_ERROR("WebGL: the context makes no render target of {} x {}", width, height);
            return {};
        }
        WebGlHandles handles;
        handles.texture = CreateWebGlTexture(GL_SRGB8_ALPHA8, width, height, 1);
        handles.framebuffer = handles.texture != 0 ? CreateWebGlFramebuffer(handles.texture) : 0;
        glBindTexture(GL_TEXTURE_2D, 0);
        if (handles.framebuffer == 0) {
            LOG_ERROR("WebGL: a render target of {} x {} could not be made", width, height);
            handles.Release();
            return {};
        }
        return New<WebGlRenderTarget>(width, height, objects, handles);
    }

}  // namespace BECore
