#include "PostChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        size_t OperatorIndex(Tonemap tonemap) {
            return static_cast<size_t>(tonemap) - static_cast<size_t>(Tonemap::Aces);
        }

    }  // namespace

    PipelineDesc PostChain::MakeTonemapPipelineDesc(Tonemap tonemap) {
        return MakeFullScreenPipelineDesc(tonemap == Tonemap::Agx ? PoolString(ShaderIds::tonemapAgx) : PoolString(ShaderIds::tonemapAces), sizeof(TonemapConstants), ColorFormat::Output,
                                          BlendMode::Alpha);
    }

    std::expected<void, String> PostChain::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings) {
        if (settings.tonemap == Tonemap::None) {
            return std::unexpected(String("PostChain: no tonemap to draw"));
        }
        if (!(settings.exposure > 0.0f)) {
            return std::unexpected(Format("PostChain: the exposure must be above 0, not {}", settings.exposure));
        }
        if (width == 0 || height == 0) {
            return std::unexpected(String("PostChain: the output has no size"));
        }
        if (!device.SupportsColorFormat(ColorFormat::Rgba16Float)) {
            return std::unexpected(String("PostChain: the device has no float color target"));
        }
        IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[OperatorIndex(settings.tonemap)];
        if (!pipeline) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(MakeTonemapPipelineDesc(settings.tonemap));
            if (!made) {
                return std::unexpected(Format("PostChain: the pipeline {} was refused: {}", MakeTonemapPipelineDesc(settings.tonemap).shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        if (!_target || _target->GetWidth() != width || _target->GetHeight() != height) {
            _target = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
            if (!_target) {
                return std::unexpected(Format("PostChain: no float target of {} x {}", width, height));
            }
        }
        _tonemap = settings.tonemap;
        _exposure = settings.exposure;
        return {};
    }

    void PostChain::Resolve(IGpuDevice& device, const PassDesc& outputPass) {
        PassDesc pass;
        pass.target = outputPass.target;
        pass.colorLoadOp = PassLoadOp::Clear;
        pass.clearColor = outputPass.clearColor;
        pass.debugName = _pipelines[OperatorIndex(_tonemap)]->GetDesc().shader;
        device.BeginPass(pass);
        device.SetPipeline(*_pipelines[OperatorIndex(_tonemap)]);
        device.SetTargetTexture(0, *_target);
        const TonemapConstants constants{_exposure, {}};
        device.SetConstants(ConstantsSlot::Frame, {reinterpret_cast<const std::byte*>(&constants), sizeof(constants)});
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());
        device.EndPass();
    }

    void PostChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void PostChain::Reset() {
        _target = {};
        _pipelines = {};
        _tonemap = Tonemap::None;
    }

}  // namespace BECore
