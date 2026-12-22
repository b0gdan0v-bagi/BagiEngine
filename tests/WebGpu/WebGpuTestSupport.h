#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <CoreWebGpu/WebGpuPageDevice.h>
#include <CoreWebGpu/WebGpuRendererBackend.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The device reports an error some time after the call that made it, so @p backend waits for its queue first. The count runs over the
    /// whole page: a case compares with the one it took at its start
    inline void ExpectNoWebGpuErrorSince(WebGpuRendererBackend& backend, int errorsBefore) {
        backend.WaitIdle();
        EXPECT_EQ(GetWebGpuPageErrorCount(), errorsBefore) << "the device reported errors: the console has them";
    }

    /// Runs @p body with a backend started off screen with a back buffer of @p width x @p height, expects no device error of it and destroys it
    inline void WithWebGpuBackend(uint32_t width, uint32_t height, FunctionRef<void(WebGpuRendererBackend& backend)> body) {
        EngineEnvironment::EnsureCoreServices();
        const int errorsBefore = GetWebGpuPageErrorCount();
        const IntrusivePtr<WebGpuRendererBackend> backend = New<WebGpuRendererBackend>();
        ASSERT_TRUE(backend->InitializeOffscreen(width, height)) << GetWebGpuPageDeviceReason().c_str();
        body(*backend);
        ExpectNoWebGpuErrorSince(*backend, errorsBefore);
        backend->Destroy();
    }

}  // namespace BECore::Tests
