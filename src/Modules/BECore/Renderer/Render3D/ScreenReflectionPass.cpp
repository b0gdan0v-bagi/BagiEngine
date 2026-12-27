#include "ScreenReflectionPass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/EnvironmentBinding.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <cmath>

namespace BECore {

    namespace {

        // The texture slots of Lit3D.slang with REFLECT
        constexpr uint32_t kBaseColorSlot = 0;
        constexpr uint32_t kNormalSlot = 1;
        constexpr uint32_t kMetallicRoughnessSlot = 2;
        constexpr uint32_t kOcclusionSlot = 3;
        constexpr uint32_t kDepthSlot = 4;
        constexpr uint32_t kSourceSlot = 5;
        constexpr uint32_t kEnvironmentSlot = 6;
        constexpr uint32_t kAmbientOcclusionSlot = 7;

        template <typename T>
        Span<const std::byte> BytesOf(const T& value) {
            return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
        }

    }  // namespace

    PipelineDesc ScreenReflectionPass::MakePipelineDesc(CullMode cull) {
        PipelineDesc desc = Renderer3D::MakeInstancedSurfaceLitPipelineDesc();
        desc.shader = ShaderIds::lit3DReflectInstanced;
        desc.cullMode = cull;
        desc.depthTest = false;
        desc.depthWrite = false;
        desc.depthFormat = DepthFormat::None;
        desc.blend = BlendMode::Add;
        desc.colorFormat = ColorFormat::Rgba16Float;
        desc.drawConstantsSize = sizeof(ScreenReflectionConstants);
        desc.debugName = desc.shader;
        return desc;
    }

    bool ScreenReflectionPass::Select(Span<const InstanceBatch> draws, Span<const InstanceData> instances, uint32_t translucentBegin, float maxRoughness) {
        _draws.clear();
        for (const InstanceBatch& draw : draws) {
            if (draw.material != nullptr || draw.skinned || draw.fades || draw.firstInstance >= translucentBegin) {
                continue;
            }
            // A run of one binding may reach into the see-through instances
            const uint32_t count = std::min(draw.instanceCount, translucentBegin - draw.firstInstance);
            const Span<const InstanceData> own = instances.subspan(draw.firstInstance, count);
            const bool smooth = draw.metallicRoughnessMap != nullptr || std::any_of(own.begin(), own.end(), [maxRoughness](const InstanceData& data) { return data.pbr.y < maxRoughness; });
            if (!smooth) {
                continue;
            }
            InstanceBatch reflective = draw;
            reflective.instanceCount = count;
            _draws.push_back(reflective);
        }
        return !_draws.empty();
    }

    std::expected<void, String> ScreenReflectionPass::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height) {
        for (const InstanceBatch& draw : _draws) {
            IntrusivePtr<IGpuPipeline>& pipeline = _pipelines[draw.cull == CullMode::None ? 1 : 0];
            if (pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(draw.cull == CullMode::None ? CullMode::None : CullMode::Back);
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("ScreenReflectionPass: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        return _source.Prepare(renderer, device, width, height);
    }

    void ScreenReflectionPass::Record(IGpuDevice& device, const ScreenReflectionInput& input, const GpuFrameInstances& instances) {
        if (instances.Empty()) {
            return;
        }
        _source.Record(device, *input.color);

        PassDesc pass;
        pass.target = input.color;
        pass.colorLoadOp = PassLoadOp::Load;
        pass.debugName = ShaderIds::lit3DReflectInstanced;
        device.BeginPass(pass);

        const float width = static_cast<float>(input.color->GetWidth());
        const float height = static_cast<float>(input.color->GetHeight());
        ScreenReflectionConstants constants;
        constants.nearPlane = input.nearPlane;
        constants.farPlane = input.farPlane;
        constants.tanHalfFovY = input.tanHalfFovY;
        constants.strength = std::min(input.settings.strength, 1.0f);
        constants.size = Vec2{width, height};
        constants.texelSize = Vec2{1.0f / width, 1.0f / height};
        constants.maxRoughness = input.settings.maxRoughness;
        constants.maxDistance = input.settings.maxDistance;
        constants.thickness = input.settings.thickness;

        const auto bindMap = [&](uint32_t slot, ITexture* texture, const TextureWrapping& wrap) {
            if (texture == nullptr) {
                device.SetTexture(slot, *input.white);
                return;
            }
            device.SetTexture(slot, *texture, TextureSampling{.wrap = wrap, .anisotropy = input.anisotropy});
        };
        const IGpuPipeline* bound = nullptr;
        for (const InstanceBatch& draw : _draws) {
            IGpuPipeline& pipeline = *_pipelines[draw.cull == CullMode::None ? 1 : 0];
            if (bound != &pipeline) {
                bound = &pipeline;
                device.SetPipeline(pipeline);
                // A change of pipeline drops the constants
                device.SetConstants(ConstantsSlot::Frame, BytesOf(*input.frame));
                device.SetDepthTexture(kDepthSlot, *input.depth);
                device.SetTargetTexture(kSourceSlot, _source.GetAtlas());
                BindEnvironment(device, kEnvironmentSlot, *input.environment);
                if (input.occlusion != nullptr) {
                    device.SetTargetTexture(kAmbientOcclusionSlot, *input.occlusion);
                } else {
                    device.SetTexture(kAmbientOcclusionSlot, *input.white);
                }
            }
            constants.maps = Vec4{draw.normalMap != nullptr ? 1.0f : 0.0f, draw.metallicRoughnessMap != nullptr ? 1.0f : 0.0f, 0.0f, 0.0f};
            device.SetConstants(ConstantsSlot::Draw, BytesOf(constants));
            bindMap(kBaseColorSlot, draw.texture, draw.wraps.baseColor);
            bindMap(kNormalSlot, draw.normalMap, draw.wraps.normal);
            bindMap(kMetallicRoughnessSlot, draw.metallicRoughnessMap, draw.wraps.metallicRoughness);
            bindMap(kOcclusionSlot, draw.occlusionMap, draw.wraps.occlusion);
            device.SetVertexBuffer(draw.mesh->GetVertexBuffer());
            device.SetIndexBuffer(draw.mesh->GetIndexBuffer(), Mesh::GetIndexType());
            device.SetFrameInstances(instances, draw.firstInstance);
            device.DrawIndexedInstanced(draw.mesh->IndexCount(), 0, 0, draw.instanceCount);
        }
        device.EndPass();
    }

    void ScreenReflectionPass::Release() {
        _source.Release();
    }

    void ScreenReflectionPass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        _source.FollowShaderReplacements(device, library, seenRevision);
        for (IntrusivePtr<IGpuPipeline>& pipeline : _pipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

    void ScreenReflectionPass::Reset() {
        _source.Reset();
        _pipelines = {};
        _draws.clear();
    }

}  // namespace BECore
