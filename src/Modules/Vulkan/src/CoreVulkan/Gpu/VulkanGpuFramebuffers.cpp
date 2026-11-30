#include "VulkanGpuFramebuffers.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    VkFramebuffer VulkanGpuFramebuffers::Get(VkRenderPass renderPass, VkImageView colorView, VkImageView depthView, VkExtent2D extent) {
        for (const Entry& entry : _entries) {
            if (entry.colorView == colorView && entry.depthView == depthView) {
                return entry.framebuffer->Get().framebuffer;
            }
        }

        const Array<VkImageView, 2> views{colorView, depthView};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = renderPass;
        framebufferInfo.attachmentCount = depthView != VK_NULL_HANDLE ? 2 : 1;
        framebufferInfo.pAttachments = views.data();
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1;

        VulkanGpuHandles handles;
        if (const VkResult result = vkCreateFramebuffer(_device, &framebufferInfo, nullptr, &handles.framebuffer); result != VK_SUCCESS) {
            LOG_ERROR("Vulkan: vkCreateFramebuffer of a GPU pass failed with VkResult {}", static_cast<int>(result));
            return VK_NULL_HANDLE;
        }
        _entries.push_back(Entry{colorView, depthView, MakeUnique<VulkanOwnedHandles>(*_queue, handles)});
        return handles.framebuffer;
    }

    void VulkanGpuFramebuffers::Drop(VkImageView view) {
        _entries.erase(std::remove_if(_entries.begin(), _entries.end(), [view](const Entry& entry) { return entry.colorView == view || entry.depthView == view; }), _entries.end());
    }

}  // namespace BECore
