#pragma once

#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <cstdint>

namespace BECore {

    /// A depth attachment. It is an object the caller makes and keeps (IGpuDevice::CreateDepthTexture()) and names in PassDesc::depth, not a
    /// hidden buffer of the device: next to a colour attachment it has to match the size of the target, which the caller knows to change, and a
    /// shadow map is the same object with a size of its own. It is not an ITexture (no pixels to upload, nothing 2D draws): a later pass reads
    /// it through IGpuDevice::SetDepthTexture().
    class IGpuDepthTexture : public RefCounted {
    public:
        ~IGpuDepthTexture() override = default;

        [[nodiscard]] virtual uint32_t GetWidth() const = 0;
        [[nodiscard]] virtual uint32_t GetHeight() const = 0;
        [[nodiscard]] virtual DepthFormat GetFormat() const = 0;
    };

}  // namespace BECore
