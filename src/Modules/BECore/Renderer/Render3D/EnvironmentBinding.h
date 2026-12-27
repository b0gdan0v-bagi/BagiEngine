#pragma once

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureSampling.h>
#include <cstdint>

namespace BECore {

    /// Binds an environment map, or the white texture in its place. It repeats in u, since its first and last columns are neighbours on the
    /// sphere, and clamps in v, where the edges are the poles (and, in the texture of two skies, one of them stacked on the other)
    inline void BindEnvironment(IGpuDevice& device, uint32_t slot, ITexture& environment) {
        device.SetTexture(slot, environment, TextureSampling{.wrap = {.u = TextureWrap::Repeat, .v = TextureWrap::Clamp}});
    }

}  // namespace BECore
