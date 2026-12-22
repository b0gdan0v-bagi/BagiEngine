#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    constexpr size_t kPixelChannels = 4;
    // The conversion to linear space and back may round differently from driver to driver
    constexpr int kPixelTolerance = 3;

    /// One frame cleared to @p clearColor with the draws of @p draw, read back. A failure of the case and an empty image when there is none.
    inline PixelBuffer CaptureFrame(IRenderer& renderer, const Color& clearColor, FunctionRef<void()> draw) {
        Optional<CaptureResult> taken;
        renderer.BeginFrame(clearColor);
        draw();
        renderer.RequestCapture([&taken](CaptureResult result) { taken = std::move(result); });
        renderer.Present();
        // A backend that answers frames later (WebGPU in the test page) answers while it waits for its GPU
        renderer.WaitIdle();
        if (!taken) {
            ADD_FAILURE() << "Present() did not serve the capture";
            renderer.RequestCapture({});  // the callback must not outlive `taken`: a newer request answers it now
            return {};
        }
        if (!taken->has_value()) {
            ADD_FAILURE() << "the capture failed: " << taken->error().c_str();
            return {};
        }
        return std::move(taken->value());
    }

    inline void ExpectPixel(const PixelBuffer& image, uint32_t x, uint32_t y, const Color& expected) {
        const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
        if (x >= image.width || y >= image.height || offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << x << ", " << y << ") in an image of " << image.width << " x " << image.height;
            return;
        }
        const Array<uint8_t, kPixelChannels> wanted{expected.r, expected.g, expected.b, expected.a};
        for (size_t channel = 0; channel < kPixelChannels; ++channel) {
            EXPECT_NEAR(static_cast<int>(image.rgba[offset + channel]), static_cast<int>(wanted[channel]), kPixelTolerance) << "pixel (" << x << ", " << y << "), channel " << channel;
        }
    }

}  // namespace BECore::Tests
