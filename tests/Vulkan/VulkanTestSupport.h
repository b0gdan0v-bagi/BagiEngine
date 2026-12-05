#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // ctest shows the entry as skipped when its output holds this text (CMakeLists.txt of this folder): print it only without a driver
    inline constexpr const char* kNoVulkanDriverMessage = "No Vulkan driver on this machine: the case needs one";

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

}  // namespace BECore::Tests
