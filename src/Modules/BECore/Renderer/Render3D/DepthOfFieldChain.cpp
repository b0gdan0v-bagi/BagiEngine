#include "DepthOfFieldChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/DepthOfField.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        constexpr uint32_t kMinOutputSide = 4;  // half of it still has a neighbour for the taps
        // The shader divides by the cap; a smaller one blurs nothing anyway
        constexpr float kMinMaxBlur = 0.001f;
        // What a clearing pass clears to: the blend stores what the shader wrote only over zeros (DepthOfField.slang)
        constexpr Color kClearColor{0, 0, 0, 0};
        constexpr uint32_t kDepthSlotOfPrefilter = 1;
        constexpr uint32_t kCocSlot = 1;  // of the fill and the composite
        constexpr uint32_t kDepthSlotOfComposite = 2;

        size_t StepIndex(DepthOfFieldStep step) {
            return static_cast<size_t>(step);
        }

        uint32_t HalfSide(uint32_t side) {
            return (side + 1) / 2;
        }

        PoolString ShaderOf(DepthOfFieldStep step) {
            switch (step) {
                case DepthOfFieldStep::Prefilter:
                    return PoolString(ShaderIds::depthOfFieldPrefilter);
                case DepthOfFieldStep::Gather:
                    return PoolString(ShaderIds::depthOfFieldGather);
                case DepthOfFieldStep::Fill:
                    return PoolString(ShaderIds::depthOfFieldFill);
                case DepthOfFieldStep::Composite:
                    break;
            }
            return PoolString(ShaderIds::depthOfFieldComposite);
        }

    }  // namespace

    PipelineDesc DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep step) {
        return MakeFullScreenPipelineDesc(ShaderOf(step), sizeof(DepthOfFieldConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    std::expected<void, String> DepthOfFieldChain::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const DepthOfFieldSettings& settings) {
        if (!IsDepthOfFieldOn(settings)) {
            return std::unexpected(String("DepthOfFieldChain: the aperture, the focus distance or the largest blur is not above 0"));
        }
        if (!device.SupportsColorFormat(ColorFormat::Rgba16Float)) {
            return std::unexpected(String("DepthOfFieldChain: the device has no float color target"));
        }
        if (width < kMinOutputSide || height < kMinOutputSide) {
            return std::unexpected(Format("DepthOfFieldChain: the output of {} x {} is too small", width, height));
        }
        for (size_t step = 0; step < kStepCount; ++step) {
            IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[step];
            if (pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(static_cast<DepthOfFieldStep>(step));
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("DepthOfFieldChain: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        if (_width != width || _height != height) {
            Release();
            for (IntrusivePtr<IRenderTarget>* target : {&_prefiltered, &_gathered, &_filled}) {
                *target = renderer.CreateColorTarget(HalfSide(width), HalfSide(height), ColorFormat::Rgba16Float);
                if (!*target) {
                    Release();
                    return std::unexpected(Format("DepthOfFieldChain: no float target of {} x {}", HalfSide(width), HalfSide(height)));
                }
            }
            _width = width;
            _height = height;
        }
        _settings = settings;
        return {};
    }

    void DepthOfFieldChain::Record(IGpuDevice& device, IRenderTarget& hdr, const SceneDepth& depth) {
        ASSERT(_filled, "Record() follows a successful Prepare()");
        const DepthOfFieldLens lens = MakeDepthOfFieldLens(_settings, _height, depth.tanHalfFovY);
        const uint32_t halfWidth = _prefiltered->GetWidth();
        const uint32_t halfHeight = _prefiltered->GetHeight();
        DepthOfFieldConstants constants;
        constants.camera = SceneDepthConstants{depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, Vec2{1.0f / static_cast<float>(_width), 1.0f / static_cast<float>(_height)}, {}};
        constants.farBlur = lens.farBlur;
        constants.focusDistance = lens.focusDistance;
        constants.maxBlur = std::max(lens.maxBlur, kMinMaxBlur);
        constants.halfTexelSize = Vec2{1.0f / static_cast<float>(halfWidth), 1.0f / static_cast<float>(halfHeight)};

        const auto pipelineOf = [this](DepthOfFieldStep step) -> IGpuPipeline& { return *_pipelines[StepIndex(step)]; };
        const auto draw = [&device, &constants](uint32_t width, uint32_t height) {
            SetFrameConstants(device, constants);
            DrawFullScreenTriangle(device, width, height);
            device.EndPass();
        };

        BeginFullScreenPass(device, pipelineOf(DepthOfFieldStep::Prefilter), _prefiltered.Get(), hdr, PassLoadOp::Clear, kClearColor);
        device.SetDepthTexture(kDepthSlotOfPrefilter, *depth.texture);
        draw(halfWidth, halfHeight);

        BeginFullScreenPass(device, pipelineOf(DepthOfFieldStep::Gather), _gathered.Get(), *_prefiltered, PassLoadOp::Clear, kClearColor);
        draw(halfWidth, halfHeight);

        BeginFullScreenPass(device, pipelineOf(DepthOfFieldStep::Fill), _filled.Get(), *_gathered, PassLoadOp::Clear, kClearColor);
        device.SetTargetTexture(kCocSlot, *_prefiltered);
        draw(halfWidth, halfHeight);

        BeginFullScreenPass(device, pipelineOf(DepthOfFieldStep::Composite), &hdr, *_filled, PassLoadOp::Load, kClearColor);
        device.SetTargetTexture(kCocSlot, *_prefiltered);
        device.SetDepthTexture(kDepthSlotOfComposite, *depth.texture);
        draw(_width, _height);
    }

    void DepthOfFieldChain::Release() {
        _prefiltered = {};
        _gathered = {};
        _filled = {};
        _width = 0;
        _height = 0;
    }

    void DepthOfFieldChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void DepthOfFieldChain::Reset() {
        Release();
        _pipelines = {};
    }

}  // namespace BECore
