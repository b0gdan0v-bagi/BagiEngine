#include "LdrChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/LutTexture.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kLutTextureSlot = 1;
        constexpr float kDefaultVignetteRadius = 0.5f;
        constexpr Color kIntermediateClear{0, 0, 0, 255};  // what an intermediate target holds under the triangle: nothing of it survives

        size_t PassIndex(LdrPass pass) {
            return static_cast<size_t>(pass);
        }

        bool IsLutOf(const IntrusivePtr<ITexture>& texture) {
            return texture && IsLutStrip(static_cast<uint32_t>(texture->GetWidth()), static_cast<uint32_t>(texture->GetHeight()));
        }

        /// One full-screen pass of @p pipeline that reads @p source at slot 0 and writes @p target, which it clears: the triangle replaces every pixel
        void BeginFullScreenPass(IGpuDevice& device, IGpuPipeline& pipeline, IRenderTarget* target, IRenderTarget& source, const Color& clearColor) {
            PassDesc pass;
            pass.target = target;
            pass.colorLoadOp = PassLoadOp::Clear;
            pass.clearColor = clearColor;
            pass.debugName = pipeline.GetDesc().shader;
            device.BeginPass(pass);
            device.SetPipeline(pipeline);
            device.SetTargetTexture(0, source);
        }

    }  // namespace

    LdrPass LdrChain::Steps::GradePass() const {
        if (lut && vignette) {
            return LdrPass::GradeLutVignette;
        }
        return lut ? LdrPass::GradeLut : LdrPass::GradeVignette;
    }

    LdrChain::Steps LdrChain::Clamp(const LdrSettings& settings) {
        Steps steps;
        steps.fxaa = settings.fxaa;
        // A strength that is not a number fails `> 0`, so it is off like one below 0
        steps.lutStrength = std::min(settings.grade.strength, 1.0f);
        steps.lut = IsLutOf(settings.grade.lut) && settings.grade.strength > 0.0f;
        steps.vignetteStrength = std::min(settings.vignette.strength, 1.0f);
        steps.vignette = settings.vignette.strength > 0.0f;
        steps.vignetteRadius = std::isnan(settings.vignette.radius) ? kDefaultVignetteRadius : std::clamp(settings.vignette.radius, 0.0f, 1.0f);
        return steps;
    }

    bool LdrChain::AnyStepOn(const LdrSettings& settings) {
        return Clamp(settings).Any();
    }

    PipelineDesc LdrChain::MakePipelineDesc(LdrPass pass) {
        switch (pass) {
            case LdrPass::Fxaa:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::fxaa), sizeof(FxaaConstants), ColorFormat::Output, BlendMode::Alpha);
            case LdrPass::GradeLut:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::colorGradeLut), sizeof(GradeConstants), ColorFormat::Output, BlendMode::Alpha);
            case LdrPass::GradeVignette:
                return MakeFullScreenPipelineDesc(PoolString(ShaderIds::colorGradeVignette), sizeof(GradeConstants), ColorFormat::Output, BlendMode::Alpha);
            case LdrPass::GradeLutVignette:
                break;
        }
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::colorGradeLutVignette), sizeof(GradeConstants), ColorFormat::Output, BlendMode::Alpha);
    }

    std::expected<void, String> LdrChain::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const LdrSettings& settings) {
        const Steps steps = Clamp(settings);
        if (!steps.Any()) {
            Release();
            _steps = {};
            return std::unexpected(String("LdrChain: no step is on"));
        }
        if (width == 0 || height == 0) {
            return std::unexpected(String("LdrChain: the output has no size"));
        }
        const Array<bool, kPassCount> needed{steps.fxaa, steps.lut && !steps.vignette, steps.vignette && !steps.lut, steps.lut && steps.vignette};
        for (size_t pass = 0; pass < kPassCount; ++pass) {
            IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[pass];
            if (!needed[pass] || pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(static_cast<LdrPass>(pass));
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                Release();
                return std::unexpected(Format("LdrChain: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }

        if (_width != width || _height != height) {
            Release();
        }
        if (!_first) {
            _first = renderer.CreateColorTarget(width, height, ColorFormat::Output);
        }
        if (steps.fxaa && steps.Grade()) {
            if (!_second) {
                _second = renderer.CreateColorTarget(width, height, ColorFormat::Output);
            }
        } else {
            _second = {};
        }
        if (!_first || (steps.fxaa && steps.Grade() && !_second)) {
            Release();
            return std::unexpected(Format("LdrChain: no target of {} x {}", width, height));
        }
        _width = width;
        _height = height;
        _steps = steps;
        _lutTexture = steps.lut ? settings.grade.lut : IntrusivePtr<ITexture>();
        _lutSize = steps.lut ? settings.grade.lut->GetHeight() : 0.0f;
        return {};
    }

    void LdrChain::Record(IGpuDevice& device, const PassDesc& outputPass) {
        ASSERT(_first && _steps.Any(), "Record() follows a successful Prepare()");
        if (_steps.Grade()) {
            IGpuPipeline& pipeline = *_pipelines[PassIndex(_steps.GradePass())];
            IRenderTarget* const target = _steps.fxaa ? _second.Get() : outputPass.target;
            BeginFullScreenPass(device, pipeline, target, *_first, _steps.fxaa ? kIntermediateClear : outputPass.clearColor);
            if (_steps.lut) {
                device.SetTexture(kLutTextureSlot, *_lutTexture);
            }
            const float aspectRatio = static_cast<float>(_width) / static_cast<float>(_height);
            SetFrameConstants(device, GradeConstants{_lutSize, _steps.lut ? _steps.lutStrength : 0.0f, _steps.vignette ? _steps.vignetteStrength : 0.0f, _steps.vignetteRadius, aspectRatio, {}});
            DrawFullScreenTriangle(device, _width, _height);
            device.EndPass();
        }
        if (_steps.fxaa) {
            IRenderTarget& source = _steps.Grade() ? *_second : *_first;
            BeginFullScreenPass(device, *_pipelines[PassIndex(LdrPass::Fxaa)], outputPass.target, source, outputPass.clearColor);
            SetFrameConstants(device, FxaaConstants{Vec2{1.0f / static_cast<float>(_width), 1.0f / static_cast<float>(_height)}, {}});
            DrawFullScreenTriangle(device, _width, _height);
            device.EndPass();
        }
    }

    void LdrChain::Release() {
        _first = {};
        _second = {};
        _lutTexture = {};
        _width = 0;
        _height = 0;
    }

    void LdrChain::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void LdrChain::Reset() {
        Release();
        _pipelines = {};
        _steps = {};
    }

}  // namespace BECore
