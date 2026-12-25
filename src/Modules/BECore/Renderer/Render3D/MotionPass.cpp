#include "MotionPass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    PipelineDesc MotionPass::MakeCameraPipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::cameraMotion), sizeof(CameraMotionConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    std::expected<void, String> MotionPass::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height) {
        if (!_cameraPipeline) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(MakeCameraPipelineDesc());
            if (!made) {
                return std::unexpected(Format("MotionPass: the pipeline {} was refused: {}", MakeCameraPipelineDesc().shader.ToStringView(), made.error()));
            }
            _cameraPipeline = std::move(*made);
        }
        if (!_target || _target->GetWidth() != width || _target->GetHeight() != height) {
            _target = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
            if (!_target) {
                return std::unexpected(Format("MotionPass: no float target of {} x {}", width, height));
            }
        }
        return {};
    }

    void MotionPass::Record(IGpuDevice& device, const SceneDepth& depth, const CameraView& current, const CameraView& previous) {
        ASSERT(_target && _cameraPipeline, "Record() follows a successful Prepare()");
        PassDesc pass;
        pass.target = _target.Get();
        pass.colorLoadOp = PassLoadOp::Clear;
        pass.clearColor = kIntermediateClear;
        pass.debugName = ShaderIds::cameraMotion;
        device.BeginPass(pass);
        device.SetPipeline(*_cameraPipeline);
        device.SetDepthTexture(0, *depth.texture);
        const Vec2 texelSize{1.0f / static_cast<float>(depth.texture->GetWidth()), 1.0f / static_cast<float>(depth.texture->GetHeight())};
        SetFrameConstants(device, CameraMotionConstants{PreviousFromView(current, previous), {depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, texelSize, {}}});
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());
        device.EndPass();
    }

    void MotionPass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        RemakeIfShaderReplaced(device, library, seenRevision, _cameraPipeline);
    }

}  // namespace BECore
