#include "PostChain.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        // One triangle that covers the clip square
        constexpr Array<Vec2, 3> kTriangle{Vec2{-1.0f, -1.0f}, Vec2{3.0f, -1.0f}, Vec2{-1.0f, 3.0f}};
        constexpr Array<uint32_t, 3> kTriangleIndices{0, 1, 2};
        constexpr uint32_t kPositionLocation = 0;

        size_t OperatorIndex(Tonemap tonemap) {
            return static_cast<size_t>(tonemap) - static_cast<size_t>(Tonemap::Aces);
        }

    }  // namespace

    PipelineDesc PostChain::MakeTonemapPipelineDesc(Tonemap tonemap) {
        PipelineDesc desc;
        desc.shader = tonemap == Tonemap::Agx ? PoolString(ShaderIds::tonemapAgx) : PoolString(ShaderIds::tonemapAces);
        desc.vertexLayout.stride = sizeof(Vec2);
        desc.vertexLayout.AddAttribute(kPositionLocation, VertexFormat::Float2, 0);
        desc.frameConstantsSize = sizeof(TonemapConstants);
        desc.debugName = desc.shader;
        return desc;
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
        device.SetFrameGeometry({reinterpret_cast<const std::byte*>(kTriangle.data()), sizeof(kTriangle)}, {kTriangleIndices.data(), kTriangleIndices.size()});
        device.SetViewport(Rect(0.0f, 0.0f, static_cast<float>(_target->GetWidth()), static_cast<float>(_target->GetHeight())));
        device.DrawIndexed(static_cast<uint32_t>(kTriangleIndices.size()), 0, 0);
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
