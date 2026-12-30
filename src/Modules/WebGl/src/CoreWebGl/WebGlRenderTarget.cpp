#include "WebGlRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        // Opaque black, as on the other backends. The scissor test goes back to what it was: a target may be made inside a pass, whose draws
        // it cuts
        void ClearNewTarget(uint32_t framebuffer) {
            const bool scissor = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
            ClearWebGlColor(framebuffer, Vec4{0.0f, 0.0f, 0.0f, 1.0f});
            if (scissor) {
                glEnable(GL_SCISSOR_TEST);
            }
        }

        // The colour texture and its framebuffer, both or neither
        WebGlHandles MakeTargetHandles(uint32_t width, uint32_t height, ColorFormat format) {
            WebGlHandles handles;
            handles.texture = CreateWebGlTexture(format == ColorFormat::Rgba16Float ? GL_RGBA16F : GL_SRGB8_ALPHA8, width, height, 1);
            handles.framebuffer = handles.texture != 0 ? CreateWebGlFramebuffer(handles.texture) : 0;
            glBindTexture(GL_TEXTURE_2D, 0);
            if (handles.framebuffer == 0) {
                LOG_ERROR("WebGL: a render target of {} x {} could not be made", width, height);
                handles.Release();
            } else {
                ClearNewTarget(handles.framebuffer);
            }
            return handles;
        }

    }  // namespace

    IntrusivePtr<WebGlRenderTarget> WebGlRenderTarget::Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height, ColorFormat format) {
        BE_PROFILE_SCOPE("WebGlRenderTarget::Create");
        if (width == 0 || height == 0 || width > maxSide || height > maxSide) {
            LOG_ERROR("WebGL: the context makes no render target of {} x {}", width, height);
            return {};
        }
        const WebGlHandles handles = MakeTargetHandles(width, height, format);
        if (handles.IsEmpty()) {
            return {};
        }
        return New<WebGlRenderTarget>(width, height, format, objects, handles);
    }

    bool WebGlRenderTarget::Remake() {
        const WebGlHandles handles = MakeTargetHandles(GetWidth(), GetHeight(), GetColorFormat());
        if (handles.IsEmpty()) {
            return false;
        }
        _handles.Adopt(handles);
        ForgetContent();
        return true;
    }

}  // namespace BECore
