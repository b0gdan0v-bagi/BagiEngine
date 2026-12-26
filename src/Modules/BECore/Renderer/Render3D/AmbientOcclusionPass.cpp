#include "AmbientOcclusionPass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        constexpr uint32_t kDepthTextureSlot = 0;
        constexpr uint32_t kOcclusionTextureSlot = 1;

        /// What a quality costs
        struct Level {
            uint32_t depthStep = 1;
            uint32_t taps = 0;
        };

        Level LevelOf(AmbientOcclusionQuality quality) {
            switch (quality) {
                case AmbientOcclusionQuality::Low:
                    return {2, 6};
                case AmbientOcclusionQuality::Medium:
                    return {2, 12};
                case AmbientOcclusionQuality::High:
                    break;
            }
            return {1, 16};
        }

        std::expected<void, String> MakeOnce(IGpuDevice& device, const PipelineDesc& desc, IntrusivePtr<IGpuPipeline>& pipeline) {
            if (pipeline) {
                return {};
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("AmbientOcclusionPass: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
            return {};
        }

        bool HasSize(const IntrusivePtr<IRenderTarget>& target, uint32_t width, uint32_t height) {
            return target && target->GetWidth() == width && target->GetHeight() == height;
        }

        PassDesc OverWholeOf(IRenderTarget& target, const IGpuPipeline& pipeline) {
            PassDesc pass;
            pass.target = &target;
            pass.colorLoadOp = PassLoadOp::Clear;
            pass.clearColor = kIntermediateClear;
            pass.debugName = pipeline.GetDesc().shader;
            return pass;
        }

    }  // namespace

    PipelineDesc AmbientOcclusionPass::MakeOcclusionPipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::ambientOcclusion), sizeof(AmbientOcclusionConstants), ColorFormat::Output, BlendMode::Alpha);
    }

    PipelineDesc AmbientOcclusionPass::MakeBlurPipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::ambientOcclusionBlur), sizeof(AmbientOcclusionConstants), ColorFormat::Output, BlendMode::Alpha);
    }

    std::expected<void, String> AmbientOcclusionPass::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const AmbientOcclusionSettings& settings) {
        const float strength = AmbientOcclusionStrengthOf(settings);
        if (!(strength > 0.0f)) {
            return std::unexpected(String("AmbientOcclusionPass: the effect is off"));
        }
        if (width == 0 || height == 0) {
            return std::unexpected(String("AmbientOcclusionPass: the picture has no size"));
        }
        if (std::expected<void, String> made = MakeOnce(device, MakeOcclusionPipelineDesc(), _occlusion); !made) {
            ReleaseTextures();
            return made;
        }
        if (std::expected<void, String> made = MakeOnce(device, MakeBlurPipelineDesc(), _blur); !made) {
            ReleaseTextures();
            return made;
        }

        const Level level = LevelOf(settings.quality);
        // Rounded up, so that the last row and column of an odd size have a texel of their own
        const uint32_t rawWidth = (width + level.depthStep - 1) / level.depthStep;
        const uint32_t rawHeight = (height + level.depthStep - 1) / level.depthStep;
        if (!_depth || _depth->GetWidth() != width || _depth->GetHeight() != height) {
            _depth = device.CreateDepthTexture(width, height);
        }
        if (!HasSize(_raw, rawWidth, rawHeight)) {
            _raw = renderer.CreateColorTarget(rawWidth, rawHeight, ColorFormat::Output);
        }
        if (!HasSize(_result, width, height)) {
            _result = renderer.CreateColorTarget(width, height, ColorFormat::Output);
        }
        if (!_depth || !_raw || !_result) {
            ReleaseTextures();
            return std::unexpected(Format("AmbientOcclusionPass: no depth texture or target of {} x {}", width, height));
        }
        _radius = settings.radius;
        _strength = strength;
        _taps = level.taps;
        _depthStep = level.depthStep;
        return {};
    }

    void AmbientOcclusionPass::Record(IGpuDevice& device, const SceneDepth& depth) {
        ASSERT(_depth && _raw && _result && depth.texture == _depth.Get(), "Record() follows a successful Prepare() and reads its depth");
        const uint32_t rawWidth = _raw->GetWidth();
        const uint32_t rawHeight = _raw->GetHeight();
        AmbientOcclusionConstants constants;
        constants.camera = {depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, {1.0f / static_cast<float>(_depth->GetWidth()), 1.0f / static_cast<float>(_depth->GetHeight())}, {}};
        constants.radius = _radius;
        constants.strength = _strength;
        constants.taps = static_cast<float>(_taps);
        constants.depthStep = static_cast<float>(_depthStep);
        constants.targetSize = {static_cast<float>(rawWidth), static_cast<float>(rawHeight)};

        device.BeginPass(OverWholeOf(*_raw, *_occlusion));
        device.SetPipeline(*_occlusion);
        device.SetDepthTexture(kDepthTextureSlot, *_depth);
        SetFrameConstants(device, constants);
        DrawFullScreenTriangle(device, rawWidth, rawHeight);
        device.EndPass();

        device.BeginPass(OverWholeOf(*_result, *_blur));
        device.SetPipeline(*_blur);
        device.SetDepthTexture(kDepthTextureSlot, *_depth);
        device.SetTargetTexture(kOcclusionTextureSlot, *_raw);
        SetFrameConstants(device, constants);
        DrawFullScreenTriangle(device, _result->GetWidth(), _result->GetHeight());
        device.EndPass();
    }

    void AmbientOcclusionPass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        RemakeIfShaderReplaced(device, library, seenRevision, _occlusion);
        RemakeIfShaderReplaced(device, library, seenRevision, _blur);
    }

    void AmbientOcclusionPass::ReleaseTextures() {
        _depth = {};
        _raw = {};
        _result = {};
    }

    void AmbientOcclusionPass::Reset() {
        ReleaseTextures();
        _occlusion = {};
        _blur = {};
    }

}  // namespace BECore
