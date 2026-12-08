#include "WebGlDepthTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    IntrusivePtr<WebGlDepthTexture> WebGlDepthTexture::Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("WebGlDepthTexture::Create");
        WebGlHandles handles;
        if (width > 0 && height > 0 && width <= maxSide && height <= maxSide) {
            handles.texture = CreateWebGlTexture(GL_DEPTH_COMPONENT32F, width, height, 1);
        }
        if (handles.texture == 0) {
            LOG_ERROR("WebGL: no depth texture of {} x {} can be made", width, height);
            return {};
        }
        // A depth format with a linear filter and no comparison is incomplete: it would be sampled as zeros
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        return New<WebGlDepthTexture>(width, height, objects, handles);
    }

}  // namespace BECore
