#include "BloomChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kMinOutputSide = 4;     // level 0 is half of it, and a level keeps 2 x 2 texels
        constexpr uint32_t kMinLevelSide = 2;      // a smaller level has no neighbours for the kernel
        constexpr float kMaxThreshold = 65504.0f;  // the largest finite value of the float target: a higher one passes nothing either
        constexpr float kMaxStrength = 64.0f;      // keeps the product with a pixel of the target finite

        size_t StepIndex(BloomStep step) {
            return static_cast<size_t>(step);
        }

        uint32_t LevelSide(uint32_t outputSide, uint32_t level) {
            return std::max(1u, outputSide >> (level + 1));
        }

        /// A float in [min, max]; not a number is @p fallback
        float Clamped(float value, float min, float max, float fallback) {
            return std::isnan(value) ? fallback : std::clamp(value, min, max);
        }

        template <typename T>
        void SetFrameConstants(IGpuDevice& device, const T& constants) {
            device.SetConstants(ConstantsSlot::Frame, {reinterpret_cast<const std::byte*>(&constants), sizeof(constants)});
        }

        /// One full-screen pass of @p pipeline into @p target that reads @p source at slot 0; `Load` keeps what the target holds (the add of an upsample), else it is cleared
        void RecordPass(IGpuDevice& device, IGpuPipeline& pipeline, IRenderTarget& target, IRenderTarget& source, PassLoadOp loadOp) {
            PassDesc pass;
            pass.target = &target;
            pass.colorLoadOp = loadOp;
            pass.clearColor = Color{0, 0, 0, 0};
            pass.debugName = pipeline.GetDesc().shader;
            device.BeginPass(pass);
            device.SetPipeline(pipeline);
            device.SetTargetTexture(0, source);
        }

    }  // namespace

    PipelineDesc BloomChain::MakePipelineDesc(BloomStep step) {
        switch (step) {
            case BloomStep::Threshold:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::bloomThreshold), sizeof(BloomThresholdConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
            case BloomStep::Downsample:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::bloomDownsample), sizeof(BloomSampleConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
            case BloomStep::Upsample:
                break;
        }
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::bloomUpsample), sizeof(BloomSampleConstants), ColorFormat::Rgba16Float, BlendMode::Add);
    }

    uint32_t BloomChain::FitLevels(uint32_t width, uint32_t height, uint32_t requested) {
        const uint32_t smallest = std::min(width, height);
        if (smallest < kMinOutputSide) {
            return 0;
        }
        // The last level, index n - 1, has `smallest >> n` texels on its short side
        const uint32_t fitting = static_cast<uint32_t>(std::bit_width(smallest / kMinLevelSide)) - 1;
        return std::clamp(requested, 1u, std::min(fitting, kMaxBloomLevels));
    }

    std::expected<void, String> BloomChain::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const BloomSettings& settings) {
        if (!(settings.strength > 0.0f)) {
            return std::unexpected(String("BloomChain: the strength is not above 0"));
        }
        if (!device.SupportsColorFormat(ColorFormat::Rgba16Float)) {
            return std::unexpected(String("BloomChain: the device has no float color target"));
        }
        const uint32_t levelCount = FitLevels(width, height, settings.levels);
        if (levelCount == 0) {
            return std::unexpected(Format("BloomChain: the output of {} x {} is too small", width, height));
        }
        for (size_t step = 0; step < kStepCount; ++step) {
            IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[step];
            if (pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(static_cast<BloomStep>(step));
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("BloomChain: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        if (_levelCount != levelCount || _width != width || _height != height) {
            Release();
            for (uint32_t level = 0; level < levelCount; ++level) {
                const uint32_t levelWidth = LevelSide(width, level);
                const uint32_t levelHeight = LevelSide(height, level);
                _levels[level] = renderer.CreateColorTarget(levelWidth, levelHeight, ColorFormat::Rgba16Float);
                if (!_levels[level]) {
                    Release();
                    return std::unexpected(Format("BloomChain: no float target of {} x {}", levelWidth, levelHeight));
                }
            }
            _levelCount = levelCount;
            _width = width;
            _height = height;
        }
        _strength = Clamped(settings.strength, 0.0f, kMaxStrength, 0.0f);
        _threshold = Clamped(settings.threshold, 0.0f, kMaxThreshold, 0.0f);
        _knee = _threshold * Clamped(settings.knee, 0.0f, 1.0f, 0.0f);
        return {};
    }

    void BloomChain::Record(IGpuDevice& device, IRenderTarget& hdr) {
        ASSERT(_levelCount > 0, "Record() follows a successful Prepare()");
        IGpuPipeline& threshold = *_pipelines[StepIndex(BloomStep::Threshold)];
        IGpuPipeline& downsample = *_pipelines[StepIndex(BloomStep::Downsample)];
        IGpuPipeline& upsample = *_pipelines[StepIndex(BloomStep::Upsample)];
        const auto texelOf = [](const IRenderTarget& target) { return Vec2{1.0f / static_cast<float>(target.GetWidth()), 1.0f / static_cast<float>(target.GetHeight())}; };

        RecordPass(device, threshold, *_levels[0], hdr, PassLoadOp::Clear);
        SetFrameConstants(device, BloomThresholdConstants{texelOf(hdr), _threshold, _knee});
        DrawFullScreenTriangle(device, _levels[0]->GetWidth(), _levels[0]->GetHeight());
        device.EndPass();

        for (uint32_t level = 0; level + 1 < _levelCount; ++level) {
            IRenderTarget& source = *_levels[level];
            IRenderTarget& target = *_levels[level + 1];
            RecordPass(device, downsample, target, source, PassLoadOp::Clear);
            SetFrameConstants(device, BloomSampleConstants{texelOf(source), 1.0f, 0.0f});
            DrawFullScreenTriangle(device, target.GetWidth(), target.GetHeight());
            device.EndPass();
        }

        for (uint32_t level = _levelCount - 1; level > 0; --level) {
            IRenderTarget& source = *_levels[level];
            IRenderTarget& target = *_levels[level - 1];
            RecordPass(device, upsample, target, source, PassLoadOp::Load);
            SetFrameConstants(device, BloomSampleConstants{texelOf(source), 1.0f, 0.0f});
            DrawFullScreenTriangle(device, target.GetWidth(), target.GetHeight());
            device.EndPass();
        }

        RecordPass(device, upsample, hdr, *_levels[0], PassLoadOp::Load);
        SetFrameConstants(device, BloomSampleConstants{texelOf(*_levels[0]), _strength, 0.0f});
        DrawFullScreenTriangle(device, hdr.GetWidth(), hdr.GetHeight());
        device.EndPass();
    }

    void BloomChain::Release() {
        _levels = {};
        _levelCount = 0;
        _width = 0;
        _height = 0;
    }

    void BloomChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void BloomChain::Reset() {
        Release();
        _pipelines = {};
    }

}  // namespace BECore
