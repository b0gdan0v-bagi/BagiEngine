#include "PostChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/DepthOfField.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        size_t OperatorIndex(Tonemap tonemap) {
            return static_cast<size_t>(tonemap) - static_cast<size_t>(Tonemap::Aces);
        }

        size_t ViewIndex(PostView view) {
            return static_cast<size_t>(view) - static_cast<size_t>(PostView::Depth);
        }

    }  // namespace

    PipelineDesc PostChain::MakeTonemapPipelineDesc(Tonemap tonemap) {
        return MakeFullScreenPipelineDesc(tonemap == Tonemap::Agx ? PoolString(ShaderIds::tonemapAgx) : PoolString(ShaderIds::tonemapAces), sizeof(TonemapConstants), ColorFormat::Output,
                                          BlendMode::Alpha);
    }

    PipelineDesc PostChain::MakeViewPipelineDesc(PostView view) {
        if (view == PostView::Motion) {
            return MakeFullScreenPipelineDesc(PoolString(ShaderIds::sceneMotionView), sizeof(MotionViewConstants), ColorFormat::Output, BlendMode::Alpha);
        }
        return MakeFullScreenPipelineDesc(view == PostView::Normals ? PoolString(ShaderIds::sceneNormalView) : PoolString(ShaderIds::sceneDepthView), sizeof(SceneDepthConstants), ColorFormat::Output,
                                          BlendMode::Alpha);
    }

    void PostChain::PrepareView(IGpuDevice& device, PostView view) {
        _view = PostView::Picture;
        if (view == PostView::Picture) {
            _viewFailureReported = false;
            return;
        }
        IntrusivePtr<IGpuPipeline>& pipeline = _viewPipelines[ViewIndex(view)];
        if (!pipeline) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(MakeViewPipelineDesc(view));
            if (!made) {
                if (!_viewFailureReported) {
                    _viewFailureReported = true;
                    LOG_WARNING("PostChain: the view {} is not drawn, the picture is: {}", EnumUtils<PostView>::ToString(view), made.error());
                }
                return;
            }
            pipeline = std::move(*made);
        }
        _viewFailureReported = false;
        _view = view;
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

    void PostChain::PrepareDepthOfField(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const DepthOfFieldSettings& settings) {
        _depthOfFieldActive = false;
        if (!IsDepthOfFieldOn(settings)) {
            _depthOfField.Reset();
            _depthOfFieldFailureReported = false;
            return;
        }
        const std::expected<void, String> prepared = _depthOfField.Prepare(renderer, device, width, height, settings);
        if (prepared) {
            _depthOfFieldActive = true;
            _depthOfFieldFailureReported = false;
            return;
        }
        _depthOfField.Release();
        if (!_depthOfFieldFailureReported) {
            _depthOfFieldFailureReported = true;
            LOG_WARNING("PostChain: the depth of field is not drawn, the picture is sharp: {}", prepared.error());
        }
    }

    void PostChain::PrepareMotionBlur(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const MotionBlurSettings& settings) {
        _motionBlurActive = false;
        if (!IsMotionBlurOn(settings)) {
            _motionBlur.Reset();
            _motionBlurFailureReported = false;
            return;
        }
        const std::expected<void, String> prepared = _motionBlur.Prepare(renderer, device, width, height, settings);
        if (prepared) {
            _motionBlurActive = true;
            _motionBlurFailureReported = false;
            return;
        }
        _motionBlur.Release();
        if (!_motionBlurFailureReported) {
            _motionBlurFailureReported = true;
            LOG_WARNING("PostChain: the motion blur is not drawn, the picture is sharp: {}", prepared.error());
        }
    }

    void PostChain::PrepareTemporal(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const TemporalAaSettings& settings) {
        _temporalActive = false;
        if (!settings.enabled) {
            _temporal.Reset();
            _temporalFailureReported = false;
            return;
        }
        const std::expected<void, String> prepared = _temporal.Prepare(renderer, device, width, height, settings);
        if (prepared) {
            _temporalActive = true;
            _temporalFailureReported = false;
            return;
        }
        _temporal.Release();
        if (!_temporalFailureReported) {
            _temporalFailureReported = true;
            LOG_WARNING("PostChain: the temporal anti-aliasing is not drawn, the picture has none: {}", prepared.error());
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
        PrepareView(device, settings.view);
        const PostSettings off;  // a view replaces the picture, so no step of it is made
        const PostSettings& steps = _view == PostView::Picture ? settings : off;
        PrepareBloom(renderer, device, width, height, steps.bloom);
        PrepareLdr(renderer, device, width, height, steps.ldr);
        PrepareDepthOfField(renderer, device, width, height, steps.depthOfField);
        PrepareMotionBlur(renderer, device, width, height, steps.motionBlur);
        PrepareTemporal(renderer, device, width, height, steps.taa);
        return {};
    }

    void PostChain::DrawView(IGpuDevice& device, const PassDesc& outputPass, const SceneDepth* depth, IRenderTarget* motion) {
        IGpuPipeline& pipeline = *_viewPipelines[ViewIndex(_view)];
        PassDesc pass;
        pass.target = outputPass.target;
        pass.colorLoadOp = PassLoadOp::Clear;
        pass.clearColor = outputPass.clearColor;
        pass.debugName = pipeline.GetDesc().shader;
        device.BeginPass(pass);
        device.SetPipeline(pipeline);
        if (_view == PostView::Motion) {
            device.SetTargetTexture(0, *motion);
            SetFrameConstants(device, MotionViewConstants{kMotionViewScale, {}});
        } else {
            device.SetDepthTexture(0, *depth->texture);
            const Vec2 texelSize{1.0f / static_cast<float>(depth->texture->GetWidth()), 1.0f / static_cast<float>(depth->texture->GetHeight())};
            SetFrameConstants(device, SceneDepthConstants{depth->nearPlane, depth->farPlane, depth->tanHalfFovY, depth->aspect, texelSize, {}});
        }
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());
        device.EndPass();
    }

    void PostChain::Resolve(IGpuDevice& device, const PassDesc& outputPass, const SceneDepth* depth, IRenderTarget* motion, const TemporalInput* temporal, float interval) {
        const bool hasViewInput = _view == PostView::Motion ? motion != nullptr : depth != nullptr;
        if (_view != PostView::Picture && hasViewInput) {
            DrawView(device, outputPass, depth, motion);
            return;
        }
        if (_temporalActive && temporal != nullptr && depth != nullptr && motion != nullptr) {
            _temporal.Record(device, *_target, *depth, *motion, *temporal);
        }
        if (_depthOfFieldActive && depth != nullptr) {
            _depthOfField.Record(device, *_target, *depth);
        }
        // What the bloom and the tonemap read
        IRenderTarget* picture = _target.Get();
        if (_motionBlurActive && depth != nullptr && motion != nullptr) {
            picture = &_motionBlur.Record(device, *_target, *depth, *motion, interval);
        }
        if (_bloomActive) {
            _bloom.Record(device, *picture);
        }
        IGpuPipeline& pipeline = *_pipelines[OperatorIndex(_tonemap)];
        IRenderTarget* const target = _ldrActive ? &_ldr.FirstTarget() : outputPass.target;
        BeginFullScreenPass(device, pipeline, target, *picture, PassLoadOp::Clear, _ldrActive ? kIntermediateClear : outputPass.clearColor);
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
        _depthOfField.FollowShaderReplacements(device, library, seenRevision);
        _motionBlur.FollowShaderReplacements(device, library, seenRevision);
        _temporal.FollowShaderReplacements(device, library, seenRevision);
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
        for (IntrusivePtr<IGpuPipeline>& pipeline : _viewPipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void PostChain::ReleaseTargets() {
        _target = {};
        _bloom.Release();
        _bloomActive = false;
        _ldr.Release();
        _ldrActive = false;
        _depthOfField.Release();
        _depthOfFieldActive = false;
        _motionBlur.Release();
        _motionBlurActive = false;
        _temporal.Release();
        _temporalActive = false;
    }

    void PostChain::Reset() {
        _target = {};
        _pipelines = {};
        _viewPipelines = {};
        _view = PostView::Picture;
        _viewFailureReported = false;
        _bloom.Reset();
        _bloomActive = false;
        _bloomFailureReported = false;
        _ldr.Reset();
        _ldrActive = false;
        _ldrFailureReported = false;
        _depthOfField.Reset();
        _depthOfFieldActive = false;
        _depthOfFieldFailureReported = false;
        _motionBlur.Reset();
        _motionBlurActive = false;
        _motionBlurFailureReported = false;
        _temporal.Reset();
        _temporalActive = false;
        _temporalFailureReported = false;
        _tonemap = Tonemap::None;
    }

}  // namespace BECore
