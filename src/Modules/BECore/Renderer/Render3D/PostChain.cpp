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
        if (const std::expected<void, String> made = MakePipelineOnce(device, MakeViewPipelineDesc(view), pipeline, "PostChain"); !made) {
            if (!_viewFailureReported) {
                _viewFailureReported = true;
                LOG_WARNING("PostChain: the view {} is not drawn, the picture is: {}", EnumUtils<PostView>::ToString(view), made.error());
            }
            return;
        }
        _viewFailureReported = false;
        _view = view;
    }

    void PostChain::PrepareSteps(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings) {
        _bloomStep.Prepare(
            settings.bloom.strength > 0.0f, [&] { return _bloom.Prepare(renderer, device, width, height, settings.bloom); }, [this] { _bloom.Release(); },
            "PostChain: the bloom is not drawn, the picture has none");
        _ldrStep.Prepare(
            LdrChain::AnyStepOn(settings.ldr), [&] { return _ldr.Prepare(renderer, device, width, height, settings.ldr); }, [this] { _ldr.Release(); },
            "PostChain: the LDR steps are not drawn, the picture has none");
        _depthOfFieldStep.Prepare(
            IsDepthOfFieldOn(settings.depthOfField), [&] { return _depthOfField.Prepare(renderer, device, width, height, settings.depthOfField); }, [this] { _depthOfField.Release(); },
            "PostChain: the depth of field is not drawn, the picture is sharp");
        _motionBlurStep.Prepare(
            IsMotionBlurOn(settings.motionBlur), [&] { return _motionBlur.Prepare(renderer, device, width, height, settings.motionBlur); }, [this] { _motionBlur.Release(); },
            "PostChain: the motion blur is not drawn, the picture is sharp");
        _taaStep.Prepare(
            settings.taa.enabled, [&] { return _temporal.Prepare(renderer, device, width, height, settings.taa); }, [this] { _temporal.Release(); },
            "PostChain: the temporal anti-aliasing is not drawn, the picture has none");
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
        if (std::expected<void, String> made = MakePipelineOnce(device, MakeTonemapPipelineDesc(settings.tonemap), _pipelines[OperatorIndex(settings.tonemap)], "PostChain"); !made) {
            return made;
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
        PrepareSteps(renderer, device, width, height, _view == PostView::Picture ? settings : off);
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
            SetFrameConstants(device, MakeSceneDepthConstants(*depth, depth->texture->GetWidth(), depth->texture->GetHeight()));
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
        if (_taaStep.IsActive() && temporal != nullptr && depth != nullptr && motion != nullptr) {
            _temporal.Record(device, *_target, *depth, *motion, *temporal);
        }
        if (_depthOfFieldStep.IsActive() && depth != nullptr) {
            _depthOfField.Record(device, *_target, *depth);
        }
        // What the bloom and the tonemap read
        IRenderTarget* picture = _target.Get();
        if (_motionBlurStep.IsActive() && depth != nullptr && motion != nullptr) {
            picture = &_motionBlur.Record(device, *_target, *depth, *motion, interval);
        }
        if (_bloomStep.IsActive()) {
            _bloom.Record(device, *picture);
        }
        IGpuPipeline& pipeline = *_pipelines[OperatorIndex(_tonemap)];
        IRenderTarget* const target = _ldrStep.IsActive() ? &_ldr.FirstTarget() : outputPass.target;
        BeginFullScreenPass(device, pipeline, target, *picture, PassLoadOp::Clear, _ldrStep.IsActive() ? kIntermediateClear : outputPass.clearColor);
        SetFrameConstants(device, TonemapConstants{_exposure, {}});
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());
        device.EndPass();
        if (_ldrStep.IsActive()) {
            _ldr.Record(device, outputPass);
        }
    }

    void PostChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        _bloom.FollowShaderReplacements(device, library, seenRevision);
        _ldr.FollowShaderReplacements(device, library, seenRevision);
        _depthOfField.FollowShaderReplacements(device, library, seenRevision);
        _motionBlur.FollowShaderReplacements(device, library, seenRevision);
        _temporal.FollowShaderReplacements(device, library, seenRevision);
        RemakeIfShaderReplaced(device, library, seenRevision, _pipelines);
        RemakeIfShaderReplaced(device, library, seenRevision, _viewPipelines);
    }

    void PostChain::ReleaseTargets() {
        _target = {};
        _bloom.Release();
        _bloomStep.Deactivate();
        _ldr.Release();
        _ldrStep.Deactivate();
        _depthOfField.Release();
        _depthOfFieldStep.Deactivate();
        _motionBlur.Release();
        _motionBlurStep.Deactivate();
        _temporal.Release();
        _taaStep.Deactivate();
    }

    void PostChain::Reset() {
        _target = {};
        _pipelines = {};
        _viewPipelines = {};
        _view = PostView::Picture;
        _viewFailureReported = false;
        _bloom.Reset();
        _bloomStep.Reset();
        _ldr.Reset();
        _ldrStep.Reset();
        _depthOfField.Reset();
        _depthOfFieldStep.Reset();
        _motionBlur.Reset();
        _motionBlurStep.Reset();
        _temporal.Reset();
        _taaStep.Reset();
        _tonemap = Tonemap::None;
    }

}  // namespace BECore
