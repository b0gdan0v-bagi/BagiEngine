#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Types/Types.h>
#include <cmath>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    /// The whole pixels @p rect touches inside @p extent: a scissor, whose offset cannot be negative and which stays inside the framebuffer.
    /// Nothing when the rect covers no pixel of it, a rect that is not a number included.
    [[nodiscard]] inline Optional<VkRect2D> ScissorWithin(const Rect& rect, VkExtent2D extent) {
        // fmax and fmin answer the other argument for a NaN, so the casts below get a number
        const auto clampToExtent = [](float value, uint32_t limit) { return static_cast<int32_t>(std::fmin(std::fmax(value, 0.0f), static_cast<float>(limit))); };
        const int32_t left = clampToExtent(std::floor(rect.x), extent.width);
        const int32_t top = clampToExtent(std::floor(rect.y), extent.height);
        const int32_t right = clampToExtent(std::ceil(rect.x + rect.w), extent.width);
        const int32_t bottom = clampToExtent(std::ceil(rect.y + rect.h), extent.height);
        if (right <= left || bottom <= top) {
            return {};
        }
        return VkRect2D{{left, top}, {static_cast<uint32_t>(right - left), static_cast<uint32_t>(bottom - top)}};
    }

}  // namespace BECore
