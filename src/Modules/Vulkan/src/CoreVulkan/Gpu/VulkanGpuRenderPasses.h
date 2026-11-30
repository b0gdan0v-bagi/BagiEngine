#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Containers.h>
#include <vulkan/vulkan.h>

namespace BECore {

    /// What tells the render passes of GPU passes apart. Passes of one colour format that both have a depth attachment, or both have none, are
    /// compatible: a pipeline made against one draws in the other.
    struct VulkanGpuPassKey {
        VkFormat colorFormat = VK_FORMAT_UNDEFINED;
        PassLoadOp colorLoadOp = PassLoadOp::Clear;
        VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;  ///< of the colour image when the pass begins; not undefined with Load
        VkImageLayout finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        Optional<PassLoadOp> depthLoadOp;  ///< none: no depth attachment. Attachment 1, a VulkanGpuDepthTexture

        bool operator==(const VulkanGpuPassKey&) const = default;
    };

    /**
     * The render passes of GPU passes, made on first use and kept. Attachment 0 is the colour, attachment 1 the depth, if any; both are stored.
     * A pass orders itself after the attachment writes before it (another frame's into the same depth texture included) and before the later
     * draws, samples and copies of its colour image, so no barrier is needed around it for those.
     */
    class VulkanGpuRenderPasses {
    public:
        VulkanGpuRenderPasses() = default;
        ~VulkanGpuRenderPasses() = default;

        VulkanGpuRenderPasses(const VulkanGpuRenderPasses&) = delete;
        VulkanGpuRenderPasses& operator=(const VulkanGpuRenderPasses&) = delete;

        void Initialize(VkDevice device) {
            _device = device;
        }

        /// Null (logged) when the pass cannot be made or before Initialize()
        [[nodiscard]] VkRenderPass Get(const VulkanGpuPassKey& key);

        /// The GPU must be idle
        void Destroy();

    private:
        struct Entry {
            VulkanGpuPassKey key;
            VkRenderPass pass = VK_NULL_HANDLE;
        };

        VkDevice _device = VK_NULL_HANDLE;
        // A handful of variants, so a search in order
        Vector<Entry> _passes;
    };

}  // namespace BECore
