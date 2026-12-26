#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The clear colour of an intermediate target that a full-screen triangle then replaces entirely: nothing of it survives
    inline constexpr Color kIntermediateClear{0, 0, 0, 255};

    /// The description of a pipeline that draws a full-screen triangle (`Float2` clip-space position at location 0) with @p shader, without depth
    [[nodiscard]] PipelineDesc MakeFullScreenPipelineDesc(PoolString shader, uint32_t frameConstantsSize, ColorFormat format, BlendMode blend);

    /**
     * @brief Draws one triangle that covers the clip square into the open pass: the geometry, a viewport of @p width x @p height and the draw
     *
     * The pass, its pipeline, texture and constants are the caller's. The triangle comes from the frame geometry, so nothing is kept.
     */
    void DrawFullScreenTriangle(IGpuDevice& device, uint32_t width, uint32_t height);

    /// The same into @p tile of the target, in its texels: the viewport and the scissor are the tile, so a draw into an atlas stays in its place
    void DrawFullScreenTriangle(IGpuDevice& device, const Rect& tile);

    /**
     * @brief Begins a pass of @p pipeline into @p target (null is the output being drawn into) that reads @p source at texture slot 0
     *
     * The pipeline is set and the source bound; the constants, the triangle and the end of the pass are the caller's. @p clearColor is read only when @p loadOp clears.
     */
    void BeginFullScreenPass(IGpuDevice& device, IGpuPipeline& pipeline, IRenderTarget* target, IRenderTarget& source, PassLoadOp loadOp, const Color& clearColor);

    /// Sets the Frame block of the open pass to the bytes of @p constants (a struct of Renderer3DConstants.h whose layout the pass's shader declares)
    template <typename T>
    void SetFrameConstants(IGpuDevice& device, const T& constants) {
        device.SetConstants(ConstantsSlot::Frame, {reinterpret_cast<const std::byte*>(&constants), sizeof(constants)});
    }

}  // namespace BECore
