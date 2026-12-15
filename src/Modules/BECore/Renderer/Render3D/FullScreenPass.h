#pragma once

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <cstdint>

namespace BECore {

    /// The description of a pipeline that draws a full-screen triangle (`Float2` clip-space position at location 0) with @p shader, without depth
    [[nodiscard]] PipelineDesc MakeFullScreenPipelineDesc(PoolString shader, uint32_t frameConstantsSize, ColorFormat format, BlendMode blend);

    /**
     * @brief Draws one triangle that covers the clip square into the open pass: the geometry, a viewport of @p width x @p height and the draw
     *
     * The pass, its pipeline, texture and constants are the caller's. The triangle comes from the frame geometry, so nothing is kept.
     */
    void DrawFullScreenTriangle(IGpuDevice& device, uint32_t width, uint32_t height);

}  // namespace BECore
