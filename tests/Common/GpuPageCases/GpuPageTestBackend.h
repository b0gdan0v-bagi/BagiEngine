#pragma once

#include <BECore/Renderer/ITexture.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <cstdint>

/// What a case only the two pages can give needs of its backend, implemented by the *GpuTestBackend.cpp of each
namespace BECore::Tests::GpuBackend {

    /// The stored bytes of level @p level of an RGBA8 texture of @p renderer, the top row first
    PixelBuffer ReadTextureLevel(IRenderer& renderer, const ITexture& texture, uint32_t level);

    /// Runs @p body with a backend started in a window of its own, its back buffer @p width x @p height, for a case that needs what a backend
    /// without a window has not. Expects no error of the device and destroys both after @p body
    void WithWindowBackend(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body);

}  // namespace BECore::Tests::GpuBackend
