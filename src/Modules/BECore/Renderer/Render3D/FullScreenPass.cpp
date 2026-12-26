#include "FullScreenPass.h"

#include <BECore/Math/Vec2.h>

namespace BECore {

    namespace {

        // One triangle that covers the clip square
        constexpr Array<Vec2, 3> kTriangle{Vec2{-1.0f, -1.0f}, Vec2{3.0f, -1.0f}, Vec2{-1.0f, 3.0f}};
        constexpr Array<uint32_t, 3> kTriangleIndices{0, 1, 2};
        constexpr uint32_t kPositionLocation = 0;

    }  // namespace

    PipelineDesc MakeFullScreenPipelineDesc(PoolString shader, uint32_t frameConstantsSize, ColorFormat format, BlendMode blend) {
        PipelineDesc desc;
        desc.shader = shader;
        desc.colorFormat = format;
        desc.blend = blend;
        desc.vertexLayout.stride = sizeof(Vec2);
        desc.vertexLayout.AddAttribute(kPositionLocation, VertexFormat::Float2, 0);
        desc.frameConstantsSize = frameConstantsSize;
        desc.debugName = shader;
        return desc;
    }

    void BeginFullScreenPass(IGpuDevice& device, IGpuPipeline& pipeline, IRenderTarget* target, IRenderTarget& source, PassLoadOp loadOp, const Color& clearColor) {
        PassDesc pass;
        pass.target = target;
        pass.colorLoadOp = loadOp;
        pass.clearColor = clearColor;
        pass.debugName = pipeline.GetDesc().shader;
        device.BeginPass(pass);
        device.SetPipeline(pipeline);
        device.SetTargetTexture(0, source);
    }

    namespace {

        void DrawInViewport(IGpuDevice& device, const Rect& viewport) {
            device.SetFrameGeometry({reinterpret_cast<const std::byte*>(kTriangle.data()), sizeof(kTriangle)}, {kTriangleIndices.data(), kTriangleIndices.size()});
            device.SetViewport(viewport);
            device.DrawIndexed(static_cast<uint32_t>(kTriangleIndices.size()), 0, 0);
        }

    }  // namespace

    void DrawFullScreenTriangle(IGpuDevice& device, uint32_t width, uint32_t height) {
        DrawInViewport(device, Rect(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)));
    }

    void DrawFullScreenTriangle(IGpuDevice& device, const Rect& tile) {
        device.SetScissor(tile);
        DrawInViewport(device, tile);
    }

}  // namespace BECore
