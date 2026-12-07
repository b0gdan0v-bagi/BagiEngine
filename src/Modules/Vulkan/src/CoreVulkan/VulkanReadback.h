#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanSwapchainPolicy.h>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /**
     * The picture of a back buffer or of a render target on its way to the CPU: a mapped host-visible buffer a frame copies its colour image
     * into. The buffer is made by the first copy, so a run that captures nothing has none.
     */
    class VulkanReadback {
    public:
        /// Records the copy of @p image: 8 bits a channel, made with the transfer-source usage, written as a colour attachment before, maybe
        /// sampled by a fragment shader since, and in @p layout, which it is left in. False (logged) when the buffer cannot be made; nothing
        /// is recorded then.
        [[nodiscard]] bool RecordCopy(const VulkanDevice& device, VkCommandBuffer cmd, VkImage image, VkExtent2D extent, VkImageLayout layout);
        /// What the last RecordCopy() copied, with alpha 255 when @p opaque; only after the fence of its submit has been waited on
        [[nodiscard]] PixelBuffer ReadPixels(VulkanSwapchainPolicy::CaptureOrder order, bool opaque) const;
        /// Nothing may be pending on the buffer. Safe when there is none
        void Destroy(VkDevice device);

    private:
        bool Resize(const VulkanDevice& device, VkExtent2D extent);

        VkExtent2D _extent = {};
        VulkanBufferMemory _buffer;
        // The memory of the buffer, mapped for as long as it lives (host-coherent)
        void* _mapped = nullptr;
    };

}  // namespace BECore
