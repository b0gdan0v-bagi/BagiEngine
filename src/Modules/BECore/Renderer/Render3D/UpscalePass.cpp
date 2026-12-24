#include "UpscalePass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <cmath>

namespace BECore {

    namespace {

        uint32_t ScaledSide(uint32_t side, float scale) {
            return static_cast<uint32_t>(std::max(1.0f, std::round(static_cast<float>(side) * scale)));
        }

    }  // namespace

    PipelineDesc UpscalePass::MakePipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::upscale), 0, ColorFormat::Output, BlendMode::Alpha);
    }

    std::expected<void, String> UpscalePass::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale) {
        if (!_pipeline) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(MakePipelineDesc());
            if (!made) {
                return std::unexpected(Format("UpscalePass: the pipeline {} was refused: {}", MakePipelineDesc().shader.ToStringView(), made.error()));
            }
            _pipeline = std::move(*made);
        }
        const uint32_t scaledWidth = ScaledSide(width, scale);
        const uint32_t scaledHeight = ScaledSide(height, scale);
        if (!_target || _target->GetWidth() != scaledWidth || _target->GetHeight() != scaledHeight) {
            _target = renderer.CreateColorTarget(scaledWidth, scaledHeight, ColorFormat::Output);
            if (!_target) {
                return std::unexpected(Format("UpscalePass: no target of {} x {}", scaledWidth, scaledHeight));
            }
        }
        return {};
    }

    void UpscalePass::Record(IGpuDevice& device, const PassDesc& outputPass, uint32_t width, uint32_t height) {
        ASSERT(_target && _pipeline, "Record() follows a successful Prepare()");
        BeginFullScreenPass(device, *_pipeline, outputPass.target, *_target, PassLoadOp::Clear, outputPass.clearColor);
        DrawFullScreenTriangle(device, width, height);
        device.EndPass();
    }

    void UpscalePass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        RemakeIfShaderReplaced(device, library, seenRevision, _pipeline);
    }

}  // namespace BECore
