#include "VulkanGpuRenderPasses.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuDepthTexture.h>

namespace BECore {

    namespace {

        VkAttachmentLoadOp ToVkLoadOp(PassLoadOp loadOp) {
            switch (loadOp) {
                case PassLoadOp::Clear:
                    return VK_ATTACHMENT_LOAD_OP_CLEAR;
                case PassLoadOp::Load:
                    return VK_ATTACHMENT_LOAD_OP_LOAD;
                case PassLoadOp::DontCare:
                    return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            }
            return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        }

        VkAttachmentDescription MakeAttachment(VkFormat format, PassLoadOp loadOp, VkImageLayout initialLayout, VkImageLayout finalLayout) {
            VkAttachmentDescription attachment{};
            attachment.format = format;
            attachment.samples = VK_SAMPLE_COUNT_1_BIT;
            attachment.loadOp = ToVkLoadOp(loadOp);
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = initialLayout;
            attachment.finalLayout = finalLayout;
            return attachment;
        }

        // The dependencies are part of what makes passes compatible, so they depend on nothing but the presence of the depth attachment
        Array<VkSubpassDependency, 2> MakeDependencies(bool hasDepth) {
            VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            VkAccessFlags reads = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
            if (hasDepth) {
                stages |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
                writes |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                reads |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            }

            Array<VkSubpassDependency, 2> dependencies{};

            VkSubpassDependency& before = dependencies[0];
            before.srcSubpass = VK_SUBPASS_EXTERNAL;
            before.dstSubpass = 0;
            // A target an earlier pass sampled is written only after the sample
            before.srcStageMask = stages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            before.srcAccessMask = writes;
            before.dstStageMask = stages;
            before.dstAccessMask = reads | writes;

            // The colour image changes to its final layout inside this one, so what comes next waits for the change as well
            VkSubpassDependency& after = dependencies[1];
            after.srcSubpass = 0;
            after.dstSubpass = VK_SUBPASS_EXTERNAL;
            after.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            after.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            after.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
            after.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;

            return dependencies;
        }

    }  // namespace

    VkRenderPass CreateVulkanRenderPass(VkDevice device, const VulkanGpuPassKey& key) {
        const bool hasDepth = key.depthLoadOp.has_value();
        Array<VkAttachmentDescription, 2> attachments{};
        attachments[0] = MakeAttachment(key.colorFormat, key.colorLoadOp, key.initialLayout, key.finalLayout);
        if (hasDepth) {
            // Only a Load needs the old content, and so the layout it is in
            const VkImageLayout initial = *key.depthLoadOp == PassLoadOp::Load ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
            attachments[1] = MakeAttachment(VulkanGpuDepthTexture::kFormat, *key.depthLoadOp, initial, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        }

        const VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        const VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;
        subpass.pDepthStencilAttachment = hasDepth ? &depthRef : nullptr;

        const Array<VkSubpassDependency, 2> dependencies = MakeDependencies(hasDepth);

        VkRenderPassCreateInfo passInfo{};
        passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        passInfo.attachmentCount = hasDepth ? 2 : 1;
        passInfo.pAttachments = attachments.data();
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &subpass;
        passInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
        passInfo.pDependencies = dependencies.data();

        VkRenderPass pass = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateRenderPass(device, &passInfo, nullptr, &pass); result != VK_SUCCESS) {
            LOG_ERROR("Vulkan: vkCreateRenderPass failed with VkResult {}", static_cast<int>(result));
            return VK_NULL_HANDLE;
        }
        return pass;
    }

    VkRenderPass VulkanGpuRenderPasses::Get(const VulkanGpuPassKey& key) {
        if (_device == VK_NULL_HANDLE) {
            return VK_NULL_HANDLE;
        }
        for (const Entry& entry : _passes) {
            if (entry.key == key) {
                return entry.pass;
            }
        }
        const VkRenderPass pass = CreateVulkanRenderPass(_device, key);
        if (pass != VK_NULL_HANDLE) {
            _passes.push_back(Entry{key, pass});
        }
        return pass;
    }

    void VulkanGpuRenderPasses::Destroy() {
        for (const Entry& entry : _passes) {
            vkDestroyRenderPass(_device, entry.pass, nullptr);
        }
        _passes.clear();
        _device = VK_NULL_HANDLE;
    }

}  // namespace BECore
