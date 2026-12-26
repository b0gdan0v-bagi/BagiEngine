#include "TemporalChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        /// The least weight of a new picture: the history holds about the last ten
        constexpr float kCurrentWeight = 0.1f;
        /// What the memory of a thin thing loses at each moment, so that it lasts one jitter cycle
        constexpr float kMemoryLoss = 1.0f / static_cast<float>(kJitterLength);
        // Slots of the resolve after the HDR target's, and of the sharpening
        constexpr uint32_t kHistorySlot = 1;
        constexpr uint32_t kMotionSlot = 2;
        constexpr uint32_t kDepthSlot = 3;
        constexpr uint32_t kPreviousDepthSlot = 4;
        // What the history is cleared to: the blend stores what the shader wrote only over zeros (TemporalResolve.slang)
        constexpr Color kClearColor{0, 0, 0, 0};

        size_t PassIndex(TemporalPass pass) {
            return static_cast<size_t>(pass);
        }

    }  // namespace

    PipelineDesc TemporalChain::MakePipelineDesc(TemporalPass pass) {
        if (pass == TemporalPass::Resolve) {
            return MakeFullScreenPipelineDesc(PoolString(ShaderIds::temporalResolve), sizeof(TemporalResolveConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
        }
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::temporalSharpen), sizeof(TemporalSharpenConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    std::expected<void, String> TemporalChain::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const TemporalAaSettings& settings) {
        for (size_t pass = 0; pass < kPassCount; ++pass) {
            IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[pass];
            if (pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(static_cast<TemporalPass>(pass));
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("TemporalChain: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        if (_width != width || _height != height) {
            Release();
            for (IntrusivePtr<IRenderTarget>& history : _histories) {
                history = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
                if (!history) {
                    Release();
                    return std::unexpected(Format("TemporalChain: no float target of {} x {}", width, height));
                }
            }
            _width = width;
            _height = height;
        }
        // A NaN is no sharpening
        _sharpness = settings.sharpness > 0.0f ? std::min(settings.sharpness, 1.0f) : 0.0f;
        return {};
    }

    bool TemporalChain::Advance(TemporalStep step, const Vec2& jitter, bool changed) {
        const bool known = step != TemporalStep::Drop && _written;
        const bool commits = known && step == TemporalStep::Commit;
        if (!known) {
            _hasHistory = false;
            _age = 0;
        } else if (commits) {
            _current = 1 - _current;
            _hasHistory = true;
            _previousJitter = _jitter;
            _age = std::min(_age + 1, static_cast<uint32_t>(1.0f / kCurrentWeight));
        }
        if (!known || changed) {
            _settled = 0;
        } else if (commits) {
            _settled = std::min(_settled + 1, kJitterLength);
        }
        _jitter = jitter;
        return commits;
    }

    void TemporalChain::Record(IGpuDevice& device, IRenderTarget& hdr, const SceneDepth& depth, IRenderTarget& motion, const TemporalInput& input) {
        ASSERT(_histories[_current], "Record() follows a successful Prepare()");
        IRenderTarget& written = *_histories[_current];
        const Vec2 texelSize{1.0f / static_cast<float>(_width), 1.0f / static_cast<float>(_height)};
        TemporalResolveConstants constants;
        constants.previousFromView = input.previousFromView;
        constants.camera = SceneDepthConstants{depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, texelSize, {}};
        constants.previousPlanes = Vec4{input.previousNearPlane, input.previousFarPlane, 0.0f, 0.0f};
        constants.jitter = Vec4{_jitter.x, _jitter.y, _previousJitter.x, _previousJitter.y};
        // The first moments after a drop count alike, until the newest has the weight it keeps
        const float weight = std::max(kCurrentWeight, 1.0f / static_cast<float>(_age + 1));
        constants.blend = Vec4{weight, _hasHistory ? 1.0f : 0.0f, kMemoryLoss, 0.0f};

        BeginFullScreenPass(device, *_pipelines[PassIndex(TemporalPass::Resolve)], &written, hdr, PassLoadOp::Clear, kClearColor);
        // Without a history nothing is read of these slots, and each still needs a texture
        device.SetTargetTexture(kHistorySlot, _hasHistory ? *_histories[1 - _current] : hdr);
        device.SetTargetTexture(kMotionSlot, motion);
        device.SetDepthTexture(kDepthSlot, *depth.texture);
        device.SetDepthTexture(kPreviousDepthSlot, _hasHistory ? *input.previousDepth : *depth.texture);
        SetFrameConstants(device, constants);
        DrawFullScreenTriangle(device, _width, _height);
        device.EndPass();

        BeginFullScreenPass(device, *_pipelines[PassIndex(TemporalPass::Sharpen)], &hdr, written, PassLoadOp::Clear, kIntermediateClear);
        SetFrameConstants(device, TemporalSharpenConstants{Vec4{_sharpness, 0.0f, texelSize.x, texelSize.y}});
        DrawFullScreenTriangle(device, _width, _height);
        device.EndPass();
        _written = true;
    }

    void TemporalChain::Release() {
        _histories = {};
        _width = 0;
        _height = 0;
        Drop();
    }

    void TemporalChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void TemporalChain::Reset() {
        Release();
        _pipelines = {};
    }

}  // namespace BECore
