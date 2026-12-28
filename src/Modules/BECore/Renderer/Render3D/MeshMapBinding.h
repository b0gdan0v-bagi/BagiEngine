#pragma once

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureSampling.h>
#include <cstdint>

namespace BECore {

    /// Binds a map of a surface as @p wrap and @p anisotropy say, or @p white where the mesh has none
    inline void BindMeshMap(IGpuDevice& device, uint32_t slot, ITexture* texture, const TextureWrapping& wrap, ITexture& white, uint32_t anisotropy) {
        if (texture == nullptr) {
            device.SetTexture(slot, white);
            return;
        }
        device.SetTexture(slot, *texture, TextureSampling{.wrap = wrap, .anisotropy = anisotropy});
    }

    /// Binds the picture of @p target, or @p white where the pass that makes it did not run
    inline void BindTargetOrWhite(IGpuDevice& device, uint32_t slot, IRenderTarget* target, ITexture& white) {
        if (target != nullptr) {
            device.SetTargetTexture(slot, *target);
        } else {
            device.SetTexture(slot, white);
        }
    }

}  // namespace BECore
