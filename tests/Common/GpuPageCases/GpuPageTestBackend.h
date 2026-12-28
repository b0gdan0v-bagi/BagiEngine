#pragma once

#include <BECore/Renderer/ITexture.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <cstdint>

/// What a case only the two pages can give needs of its backend, implemented by the *GpuTestBackend.cpp of each
namespace BECore::Tests::GpuBackend {

    /// The stored bytes of level @p level of an RGBA8 texture of @p renderer, the top row first
    PixelBuffer ReadTextureLevel(IRenderer& renderer, const ITexture& texture, uint32_t level);

}  // namespace BECore::Tests::GpuBackend
