#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // ctest shows the entry as skipped when its output holds this text (CMakeLists.txt of this folder): print it only without a driver
    inline constexpr const char* kNoVulkanDriverMessage = "No Vulkan driver on this machine: the case needs one";

    constexpr size_t kPixelChannels = 4;
    // The conversion to linear space and back may round differently from driver to driver
    constexpr int kPixelTolerance = 3;

    /// Runs @p body for every graphics device of the machine, with its index; skips the case without a driver
    inline void ForEachAdapter(FunctionRef<void(uint32_t adapter)> body) {
        VulkanDevice device;
        const std::expected<void, VulkanDeviceError> instance = device.InitializeHeadlessInstance();
        std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = std::unexpected(VulkanDeviceError::Failed);
        if (instance) {
            adapters = device.ListGraphicsDevices();
        } else {
            adapters = std::unexpected(instance.error());
        }
        device.Destroy();
        if (!adapters && adapters.error() == VulkanDeviceError::NoDriver) {
            GTEST_SKIP() << kNoVulkanDriverMessage;
        }
        ASSERT_TRUE(adapters.has_value());
        for (uint32_t adapter = 0; adapter < adapters->size(); ++adapter) {
            SCOPED_TRACE(::testing::Message() << "Vulkan adapter " << adapter);
            body(adapter);
        }
    }

    /// ForEachAdapter() with a backend started without a window, with a back buffer of @p width x @p height, destroyed after @p body (which
    /// releases its textures and targets itself)
    inline void ForEachOffscreenBackend(uint32_t width, uint32_t height, FunctionRef<void(VulkanRendererBackend& backend)> body) {
        ForEachAdapter([width, height, &body](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            const std::expected<void, VulkanDeviceError> started = backend->InitializeOffscreen(width, height, adapter);
            if (started) {
                body(*backend);
            } else {
                ADD_FAILURE() << "the backend did not start";
            }
            backend->Destroy();
        });
    }

    /// One frame cleared to @p clearColor with the draws of @p draw, read back. A failure of the case and an empty image when there is none.
    inline PixelBuffer CaptureFrame(VulkanRendererBackend& backend, const Color& clearColor, FunctionRef<void()> draw) {
        Optional<CaptureResult> taken;
        backend.BeginFrame(clearColor);
        draw();
        backend.RequestCapture([&taken](CaptureResult result) { taken = std::move(result); });
        backend.Present();
        if (!taken) {
            ADD_FAILURE() << "Present() did not serve the capture";
            backend.RequestCapture({});  // the callback must not outlive `taken`: a newer request answers it now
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
