#pragma once

#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/Logger.h>
#include <BECore/Types/Types.h>
#include <vulkan/vulkan.h>

namespace BECore {

    /// True for VK_SUCCESS. Any other result (VK_INCOMPLETE, VK_TIMEOUT included) is logged once with the name of
    /// the call and its number and gives false: it only logs, what the failure means is the caller's. For a call
    /// whose result the frame does not classify (`VulkanFramePolicy::StepAfter`); costs nothing on success
    [[nodiscard]] inline bool VulkanSucceeded(VkResult result, StringView what) {
        if (result == VK_SUCCESS) {
            return true;
        }
        LOG_ERROR("Vulkan: {} failed with VkResult {}", what, static_cast<int>(result));
        return false;
    }

}  // namespace BECore
