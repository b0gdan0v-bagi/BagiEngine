#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Containers.h>
#include <vulkan/vulkan.h>

namespace BECore {

    /// The format of ColorFormat::Rgba16Float: half floats that a pass draws unclamped, a shader samples with linear filtering and a pipeline blends
    inline constexpr VkFormat kVulkanFloatColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

    /// The Vulkan format of @p format; @p outputFormat is the one of the back buffer, which ColorFormat::Output is
    [[nodiscard]] inline VkFormat ToVkColorFormat(ColorFormat format, VkFormat outputFormat) {
        return format == ColorFormat::Rgba16Float ? kVulkanFloatColorFormat : outputFormat;
    }

    /// What tells the render passes of the backend apart, those of GPU passes and those of the 2D passes (no depth). Passes of one colour
    /// format that both have a depth attachment, or both have none, are compatible: a pipeline made against one draws in the other. So are
    /// the depth-only passes among themselves.
    struct VulkanGpuPassKey {
        VkFormat colorFormat = VK_FORMAT_UNDEFINED;  ///< undefined: no colour attachment, and the three colour fields below are left as they are
        PassLoadOp colorLoadOp = PassLoadOp::Clear;
        VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;  ///< of the colour image when the pass begins; not undefined with Load
        VkImageLayout finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        Optional<PassLoadOp> depthLoadOp;  ///< none: no depth attachment. The attachment after the colour, a VulkanGpuDepthTexture

        bool operator==(const VulkanGpuPassKey&) const = default;
    };

    /**
     * The render pass of @p key; the caller destroys it. Null (logged) when it cannot be made. The attachments are the colour, if any, then
     * the depth, if any; both are stored. The key has at least one of them.
     *
     * The depth is left in VulkanGpuDepthTexture::kReadLayout. A pass orders itself after the attachment writes before it (another frame's into
     * the same depth texture included) and the fragment samples of its attachments, and before the later draws and samples of them, the copies
     * of its colour image and the later passes into its depth texture, so no barrier is needed around it for those.
     */
    [[nodiscard]] VkRenderPass CreateVulkanRenderPass(VkDevice device, const VulkanGpuPassKey& key);

    /// The render passes of CreateVulkanRenderPass(), made on first use and kept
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
