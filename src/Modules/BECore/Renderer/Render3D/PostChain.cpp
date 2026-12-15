#include "PostChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        constexpr Color kIntermediateClear{0, 0, 0, 255};  // under the triangle of the tonemap pass into an LDR target: nothing of it survives

        size_t OperatorIndex(Tonemap tonemap) {
            return static_cast<size_t>(tonemap) - static_cast<size_t>(Tonemap::Aces);
        }

    }  // namespace

    PipelineDesc PostChain::MakeTonemapPipelineDesc(Tonemap tonemap) {
        return MakeFullScreenPipelineDesc(tonemap == Tonemap::Agx ? PoolString(ShaderIds::tonemapAgx) : PoolString(ShaderIds::tonemapAces), sizeof(TonemapConstants), ColorFormat::Output,
                                          BlendMode::Alpha);
    }

    void PostChain::PrepareBloom(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const BloomSettings& settings) {
        _bloomActive = false;
        if (!(settings.strength > 0.0f)) {
            _bloom.Release();
            _bloomFailureReported = false;
            return;
        }
        const std::expected<void, String> prepared = _bloom.Prepare(renderer, device, width, height, settings);
        if (prepared) {
            _bloomActive = true;
            _bloomFailureReported = false;
            return;
        }
        _bloom.Release();
        if (!_bloomFailureReported) {
            _bloomFailureReported = true;
            LOG_WARNING("PostChain: the bloom is not drawn, the picture has none: {}", prepared.error());
        }
    }

    void PostChain::PrepareLdr(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const LdrSettings& settings) {
        _ldrActive = false;
        if (!LdrChain::AnyStepOn(settings)) {
            _ldr.Release();
            _ldrFailureReported = false;
            return;
        }
        const std::expected<void, String> prepared = _ldr.Prepare(renderer, device, width, height, settings);
        if (prepared) {
            _ldrActive = true;
            _ldrFailureReported = false;
            return;
        }
        _ldr.Release();
        if (!_ldrFailureReported) {
            _ldrFailureReported = true;
            LOG_WARNING("PostChain: the LDR steps are not drawn, the picture has none: {}", prepared.error());
        }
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
        PrepareBloom(renderer, device, width, height, settings.bloom);
        PrepareLdr(renderer, device, width, height, settings.ldr);
        return {};
    }

    void PostChain::Resolve(IGpuDevice& device, const PassDesc& outputPass) {
        if (_bloomActive) {
            _bloom.Record(device, *_target);
        }
        PassDesc pass;
        pass.target = _ldrActive ? &_ldr.FirstTarget() : outputPass.target;
        pass.colorLoadOp = PassLoadOp::Clear;
        pass.clearColor = _ldrActive ? kIntermediateClear : outputPass.clearColor;
        pass.debugName = _pipelines[OperatorIndex(_tonemap)]->GetDesc().shader;
        device.BeginPass(pass);
        device.SetPipeline(*_pipelines[OperatorIndex(_tonemap)]);
        device.SetTargetTexture(0, *_target);
        SetFrameConstants(device, TonemapConstants{_exposure, {}});
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());
        device.EndPass();
        if (_ldrActive) {
            _ldr.Record(device, outputPass);
        }
    }

    void PostChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        _bloom.FollowShaderReplacements(device, library, seenRevision);
        _ldr.FollowShaderReplacements(device, library, seenRevision);
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void PostChain::Reset() {
        _target = {};
        _pipelines = {};
        _bloom.Reset();
        _bloomActive = false;
        _bloomFailureReported = false;
        _ldr.Reset();
        _ldrActive = false;
        _ldrFailureReported = false;
        _tonemap = Tonemap::None;
    }

}  // namespace BECore
