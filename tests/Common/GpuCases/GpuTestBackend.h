#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

// The suite of the shared cases of a topic in the executable being built. BE_GPU_SUITE_PREFIX comes from be_add_gpu_cases()
// (GpuCases.cmake); two levels, so that it is expanded before it is pasted
#define BE_GPU_SUITE_PASTE(prefix, topic) prefix##topic
#define BE_GPU_SUITE_EXPAND(prefix, topic) BE_GPU_SUITE_PASTE(prefix, topic)
#define BE_GPU_SUITE(topic) BE_GPU_SUITE_EXPAND(BE_GPU_SUITE_PREFIX, topic)

/// What a shared case needs of the backend of its executable, implemented by the *GpuTestBackend.cpp of each
namespace BECore::Tests::GpuBackend {

    /// Runs @p body with every backend the machine offers, started off screen with a back buffer of @p width x @p height and destroyed after
    /// @p body. Where there is none the case is skipped or failed, as the test support of the executable does
    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body);

    /// The frames a GPU may still be drawing
    uint32_t FramesInFlight();

    /// Whether the pictures are drawn by SwiftShader, a rasteriser in software. Asked inside the body of ForEach()
    bool DrawsOnSwiftShader();

}  // namespace BECore::Tests::GpuBackend
