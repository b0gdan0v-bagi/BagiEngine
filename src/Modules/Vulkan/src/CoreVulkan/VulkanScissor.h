#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    /// ScissorInTarget() of @p extent as Vulkan takes it
    [[nodiscard]] inline Optional<VkRect2D> ScissorWithin(const Rect& rect, VkExtent2D extent) {
        const Optional<GpuPixelRect> inside = ScissorInTarget(rect, extent.width, extent.height);
        if (!inside) {
            return {};
        }
        return VkRect2D{{static_cast<int32_t>(inside->x), static_cast<int32_t>(inside->y)}, {inside->width, inside->height}};
    }

}  // namespace BECore
