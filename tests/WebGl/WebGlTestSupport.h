#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <GLES3/gl3.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The calls of a case so far left no GL error behind
    inline void ExpectNoGlError() {
        EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    }

    /// Runs @p body with a backend started off screen with a back buffer of @p width x @p height, expects no GL error of it and destroys it
    inline void WithWebGlBackend(uint32_t width, uint32_t height, FunctionRef<void(WebGlRendererBackend& backend)> body) {
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        ASSERT_TRUE(backend->InitializeOffscreen(width, height)) << "the backend did not start";
        body(*backend);
        ExpectNoGlError();
        backend->Destroy();
    }

}  // namespace BECore::Tests
