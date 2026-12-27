#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/DriverPresence.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <Common/VulkanDrivers.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // ctest shows the entry as skipped when its output holds this text (CMakeLists.txt of this folder): print it only without a driver
    inline constexpr const char* kNoVulkanDriverMessage = "No Vulkan driver on this machine: the case needs one";

    /// What this process knows of the machine's Vulkan drivers
    inline DriverPresence& VulkanDriverPresence() {
        static DriverPresence presence;
        return presence;
    }

    /// Runs @p body for every graphics device of the machine, with its index; skips the case without a driver
    inline void ForEachAdapter(FunctionRef<void(uint32_t adapter)> body) {
        // The shaders come from the library, which finds config/shaders through the file system of the services (Vulkan/CLAUDE.md, "Build")
        EngineEnvironment::EnsureCoreServices();
        KeepVulkanDriversLoaded();
        VulkanDevice device;
        const std::expected<void, VulkanDeviceError> instance = device.InitializeHeadlessInstance();
        std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = std::unexpected(VulkanDeviceError::Failed);
        if (instance) {
            adapters = device.ListGraphicsDevices();
        } else {
            adapters = std::unexpected(instance.error());
        }
        device.Destroy();
        if (!adapters && adapters.error() == VulkanDeviceError::NoDriver && VulkanDriverPresence().MayBeAbsent("Vulkan")) {
            GTEST_SKIP() << kNoVulkanDriverMessage;
        }
        ASSERT_TRUE(adapters.has_value());
        VulkanDriverPresence().MarkSeen();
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

    /// The pixels of a render target a submitted frame has drawn
    inline PixelBuffer ReadTarget(VulkanRendererBackend& backend, IRenderTarget& target) {
        const auto& vkTarget = static_cast<const VulkanRenderTarget&>(target);
        const VulkanDevice& device = backend.GetVulkanDevice();
        PixelBuffer image;
        image.width = target.GetWidth();
        image.height = target.GetHeight();
        image.rgba.resize(static_cast<size_t>(image.width) * image.height * kPixelChannels);

        const VulkanBufferMemory readback =
            CreateBufferWithMemory(device, image.rgba.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        const VkCommandBuffer cmd = readback.buffer != VK_NULL_HANDLE ? device.BeginSingleTimeCommands(backend.GetCommandPool()) : VkCommandBuffer{VK_NULL_HANDLE};
        if (cmd == VK_NULL_HANDLE) {
            ADD_FAILURE() << "the target cannot be read back";
            return {};
        }

        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = vkTarget.GetImage();
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        // The layout a target is left in between passes: another one is a validation error here
        barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {image.width, image.height, 1};
        vkCmdCopyImageToBuffer(cmd, vkTarget.GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);

        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

        VkMemoryBarrier toHost{};
        toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
        EXPECT_TRUE(device.EndSingleTimeCommands(backend.GetCommandPool(), cmd));

        void* mapped = nullptr;
        if (vkMapMemory(device.GetDevice(), readback.memory, 0, image.rgba.size(), 0, &mapped) == VK_SUCCESS) {
            // Blue first in the image, red first in a PixelBuffer
            const auto* bgra = static_cast<const uint8_t*>(mapped);
            for (size_t i = 0; i < image.rgba.size(); i += kPixelChannels) {
                image.rgba[i] = bgra[i + 2];
                image.rgba[i + 1] = bgra[i + 1];
                image.rgba[i + 2] = bgra[i];
                image.rgba[i + 3] = bgra[i + 3];
            }
        } else {
            ADD_FAILURE() << "the readback memory cannot be mapped";
        }
        vkDestroyBuffer(device.GetDevice(), readback.buffer, nullptr);
        vkFreeMemory(device.GetDevice(), readback.memory, nullptr);
        return image;
    }

}  // namespace BECore::Tests
