#include "MotionBlurChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        struct TargetSize {
            IntrusivePtr<IRenderTarget>& target;
            uint32_t width;
            uint32_t height;
        };

        constexpr uint32_t kNeighborsSlotOfGather = 1;
        constexpr uint32_t kMotionSlotOfGather = 2;
        constexpr uint32_t kDepthSlotOfGather = 3;

        size_t StepIndex(MotionBlurStep step) {
            return static_cast<size_t>(step);
        }

        PoolString ShaderOf(MotionBlurStep step) {
            switch (step) {
                case MotionBlurStep::TileX:
                    return PoolString(ShaderIds::motionBlurTileX);
                case MotionBlurStep::TileY:
                    return PoolString(ShaderIds::motionBlurTileY);
                case MotionBlurStep::Neighbors:
                    return PoolString(ShaderIds::motionBlurNeighbors);
                case MotionBlurStep::Gather:
                    break;
            }
            return PoolString(ShaderIds::motionBlurGather);
        }

    }  // namespace

    PipelineDesc MotionBlurChain::MakePipelineDesc(MotionBlurStep step) {
        return MakeFullScreenPipelineDesc(ShaderOf(step), sizeof(MotionBlurConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    std::expected<void, String> MotionBlurChain::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const MotionBlurSettings& settings) {
        if (!IsMotionBlurOn(settings)) {
            return std::unexpected(String("MotionBlurChain: the strength or the longest streak is not above 0"));
        }
        if (width == 0 || height == 0) {
            return std::unexpected(String("MotionBlurChain: the picture has no size"));
        }
        if (!device.SupportsColorFormat(ColorFormat::Rgba16Float)) {
            return std::unexpected(String("MotionBlurChain: the device has no float color target"));
        }
        for (size_t step = 0; step < kStepCount; ++step) {
            IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[step];
            if (pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(static_cast<MotionBlurStep>(step));
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("MotionBlurChain: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        const uint32_t tileSize = MakeMotionBlurShutter(settings, width, height, kMotionBlurReferenceInterval).tileSize;
        if (_width != width || _height != height || _tileSize != tileSize) {
            Release();
            const uint32_t across = MotionBlurTileCount(width, tileSize);
            const uint32_t down = MotionBlurTileCount(height, tileSize);
            const Array<TargetSize, 4> targets{TargetSize{_columns, across, height}, TargetSize{_tiles, across, down}, TargetSize{_neighbors, across, down}, TargetSize{_blurred, width, height}};
            for (const TargetSize& made : targets) {
                made.target = renderer.CreateColorTarget(made.width, made.height, ColorFormat::Rgba16Float);
                if (!made.target) {
                    Release();
                    return std::unexpected(Format("MotionBlurChain: no float target of {} x {}", made.width, made.height));
                }
            }
            _width = width;
            _height = height;
            _tileSize = tileSize;
        }
        _settings = settings;
        return {};
    }

    IRenderTarget& MotionBlurChain::Record(IGpuDevice& device, IRenderTarget& hdr, const SceneDepth& depth, IRenderTarget& motion, float interval) {
        ASSERT(_blurred, "Record() follows a successful Prepare()");
        const MotionBlurShutter shutter = MakeMotionBlurShutter(_settings, _width, _height, interval);
        MotionBlurConstants constants;
        constants.camera = SceneDepthConstants{depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, Vec2{1.0f / static_cast<float>(_width), 1.0f / static_cast<float>(_height)}, {}};
        constants.motionToPixels = shutter.motionToPixels;
        constants.maxHalfLength = shutter.maxHalfLength;
        constants.tileSize = static_cast<float>(shutter.tileSize);
        constants.tileTexelSize = Vec2{1.0f / static_cast<float>(_tiles->GetWidth()), 1.0f / static_cast<float>(_tiles->GetHeight())};

        const auto begin = [this, &device](MotionBlurStep step, IRenderTarget& target, IRenderTarget& source) {
            BeginFullScreenPass(device, *_pipelines[StepIndex(step)], &target, source, PassLoadOp::Clear, kIntermediateClear);
        };
        const auto draw = [&device, &constants](const IRenderTarget& target) {
            SetFrameConstants(device, constants);
            DrawFullScreenTriangle(device, target.GetWidth(), target.GetHeight());
            device.EndPass();
        };

        begin(MotionBlurStep::TileX, *_columns, motion);
        draw(*_columns);

        begin(MotionBlurStep::TileY, *_tiles, *_columns);
        draw(*_tiles);

        begin(MotionBlurStep::Neighbors, *_neighbors, *_tiles);
        draw(*_neighbors);

        begin(MotionBlurStep::Gather, *_blurred, hdr);
        device.SetTargetTexture(kNeighborsSlotOfGather, *_neighbors);
        device.SetTargetTexture(kMotionSlotOfGather, motion);
        device.SetDepthTexture(kDepthSlotOfGather, *depth.texture);
        draw(*_blurred);
        return *_blurred;
    }

    void MotionBlurChain::Release() {
        _columns = {};
        _tiles = {};
        _neighbors = {};
        _blurred = {};
        _width = 0;
        _height = 0;
        _tileSize = 0;
    }

    void MotionBlurChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void MotionBlurChain::Reset() {
        Release();
        _pipelines = {};
    }

}  // namespace BECore
