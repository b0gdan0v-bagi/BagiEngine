#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <GLES3/gl3.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// What the shared cases take for the frames a GPU may still be drawing
    inline constexpr auto kWebGlFramesInFlight = static_cast<uint32_t>(WebGlFrameGeometry::kFrameCount);

    /// The backend as the active renderer, which is what picks its loader
    class ActiveWebGlRenderer {
    public:
        explicit ActiveWebGlRenderer(WebGlRendererBackend& backend) {
            CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&backend));
        }
        ~ActiveWebGlRenderer() {
            CoreManager::GetRendererManager().SetRenderer({});
        }
        ActiveWebGlRenderer(const ActiveWebGlRenderer&) = delete;
        ActiveWebGlRenderer& operator=(const ActiveWebGlRenderer&) = delete;
    };

    /// The calls of a case so far left no GL error behind
    inline void ExpectNoGlError() {
        EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    }

    /// The stored bytes of the colour of the bound framebuffer, row 0 of the framebuffer first
    inline PixelBuffer ReadBoundFramebuffer(uint32_t width, uint32_t height) {
        PixelBuffer image;
        image.width = width;
        image.height = height;
        image.rgba.resize(size_t{width} * height * kPixelChannels);
        glReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
        return image;
    }

    /// The pixels of a render target of this backend as the draws so far left it, the top row of the picture first
    inline PixelBuffer ReadWebGlTarget(IRenderTarget& target) {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<const WebGlRenderTarget&>(target).GetGlFramebuffer());
        PixelBuffer image = ReadBoundFramebuffer(target.GetWidth(), target.GetHeight());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return image;
    }

    /// Runs @p body with a backend started off screen with a back buffer of @p width x @p height, expects no GL error of it and destroys it
    inline void WithWebGlBackend(uint32_t width, uint32_t height, FunctionRef<void(WebGlRendererBackend& backend)> body) {
        // The shader library of the core services is where the backend finds its programs
        EngineEnvironment::EnsureCoreServices();
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        ASSERT_TRUE(backend->InitializeOffscreen(width, height)) << "the backend did not start";
        body(*backend);
        // A case may destroy its backend, which leaves no context to ask
        if (backend->GetGpuDevice()) {
            ExpectNoGlError();
        }
        backend->Destroy();
    }

}  // namespace BECore::Tests
