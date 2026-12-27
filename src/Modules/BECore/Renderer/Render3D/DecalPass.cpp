#include "DecalPass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/Render3D/EnvironmentBinding.h>

namespace BECore {

    namespace {

        /// The corners of the box of side 1: bit 0 of an index is the side along X, bit 1 along Y, bit 2 along Z
        constexpr Array<Vec3, 8> kBoxCorners{Vec3{-0.5f, -0.5f, -0.5f}, Vec3{0.5f, -0.5f, -0.5f}, Vec3{-0.5f, 0.5f, -0.5f}, Vec3{0.5f, 0.5f, -0.5f},
                                             Vec3{-0.5f, -0.5f, 0.5f},  Vec3{0.5f, -0.5f, 0.5f},  Vec3{-0.5f, 0.5f, 0.5f},  Vec3{0.5f, 0.5f, 0.5f}};
        /// Two triangles a face, counter-clockwise from outside the box
        constexpr Array<uint16_t, 36> kBoxIndices{4, 5, 7, 4, 7, 6,   // +Z
                                                  1, 0, 2, 1, 2, 3,   // -Z
                                                  5, 1, 3, 5, 3, 7,   // +X
                                                  0, 4, 6, 0, 6, 2,   // -X
                                                  6, 7, 3, 6, 3, 2,   // +Y
                                                  0, 1, 5, 0, 5, 4};  // -Y
        static_assert(kBoxIndices.size() == 3 * DecalPass::kBoxTriangles);

        // The slots of the shader `Decal3D`; with a shadow map it takes the slot the environment has without one
        constexpr uint32_t kDepthSlot = 0;
        constexpr uint32_t kBaseColorSlot = 1;
        constexpr uint32_t kNormalSlot = 2;
        constexpr uint32_t kMetallicRoughnessSlot = 3;
        constexpr uint32_t kFirstLightingSlot = 4;

        template <typename T>
        Span<const std::byte> BytesOf(const T& value) {
            return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
        }

    }  // namespace

    PipelineDesc DecalPass::MakePipelineDesc(bool shadowed, BlendMode blend, ColorFormat format) {
        PipelineDesc desc;
        desc.shader = ShaderIds::decal3D;
        if (shadowed) {
            desc.shader = ShaderIds::decal3DShadowed;
        }
        desc.vertexLayout = MakeDecalBoxLayout();
        desc.instanceLayout = MakeDecalInstanceLayout();
        desc.cullMode = CullMode::Front;
        desc.blend = blend;
        desc.colorFormat = format;
        desc.frameConstantsSize = sizeof(LitFrameConstants);
        desc.drawConstantsSize = sizeof(DecalDrawConstants);
        desc.debugName = desc.shader;
        return desc;
    }

    std::expected<void, String> DecalPass::Prepare(IGpuDevice& device, Span<const DecalDraw> draws, bool shadowed, ColorFormat format) {
        if (!_corners) {
            const Span<const std::byte> bytes = BytesOf(kBoxCorners);
            _corners = device.CreateBuffer({BufferUsage::Vertex, static_cast<uint32_t>(bytes.size()), ShaderIds::decal3D}, bytes);
        }
        if (!_indices) {
            const Span<const std::byte> bytes = BytesOf(kBoxIndices);
            _indices = device.CreateBuffer({BufferUsage::Index, static_cast<uint32_t>(bytes.size()), ShaderIds::decal3D}, bytes);
        }
        if (!_corners || !_indices) {
            return std::unexpected(String("DecalPass: no buffer for the box of the decals"));
        }
        for (const DecalDraw& draw : draws) {
            IntrusivePtr<IGpuPipeline>& pipeline = PipelineOf(format, shadowed, draw.blend);
            if (pipeline) {
                continue;
            }
            const PipelineDesc desc = MakePipelineDesc(shadowed, draw.blend, format);
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                return std::unexpected(Format("DecalPass: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
            }
            pipeline = std::move(*made);
        }
        return {};
    }

    void DecalPass::Record(IGpuDevice& device, const DecalPassInput& input, Span<const DecalDraw> draws, const GpuFrameInstances& instances) {
        const bool shadowed = input.shadowMap != nullptr;
        PassDesc pass = input.pass;
        pass.colorLoadOp = PassLoadOp::Load;
        pass.depth = {};
        pass.debugName = ShaderIds::decal3D;
        device.BeginPass(pass);

        const auto bindMap = [&](uint32_t slot, ITexture* texture, const TextureWrapping& wrap) {
            if (texture == nullptr) {
                device.SetTexture(slot, *input.white);
                return;
            }
            device.SetTexture(slot, *texture, TextureSampling{.wrap = wrap, .anisotropy = input.anisotropy});
        };
        const IGpuPipeline* bound = nullptr;
        for (const DecalDraw& draw : draws) {
            IGpuPipeline& pipeline = *PipelineOf(input.format, shadowed, draw.blend);
            if (bound != &pipeline) {
                bound = &pipeline;
                device.SetPipeline(pipeline);
                // A change of pipeline drops the constants
                device.SetConstants(ConstantsSlot::Frame, BytesOf(*input.frame));
                device.SetDepthTexture(kDepthSlot, *input.depth);
                uint32_t slot = kFirstLightingSlot;
                if (shadowed) {
                    device.SetDepthTexture(slot++, *input.shadowMap);
                }
                BindEnvironment(device, slot++, *input.environment);
                if (input.occlusion != nullptr) {
                    device.SetTargetTexture(slot, *input.occlusion);
                } else {
                    device.SetTexture(slot, *input.white);
                }
            }
            DecalDrawConstants constants = input.constants;
            constants.blending = Vec4{draw.blend == BlendMode::Alpha ? 1.0f : 0.0f, draw.blend == BlendMode::Multiply ? 1.0f : 0.0f, 0.0f, 0.0f};
            device.SetConstants(ConstantsSlot::Draw, BytesOf(constants));
            bindMap(kBaseColorSlot, draw.texture, draw.wraps.baseColor);
            bindMap(kNormalSlot, draw.normalMap, draw.wraps.normal);
            bindMap(kMetallicRoughnessSlot, draw.metallicRoughnessMap, draw.wraps.metallicRoughness);
            device.SetVertexBuffer(*_corners);
            device.SetIndexBuffer(*_indices, IndexType::Uint16);
            device.SetFrameInstances(instances, draw.firstInstance);
            device.DrawIndexedInstanced(static_cast<uint32_t>(kBoxIndices.size()), 0, 0, draw.instanceCount);
        }
        device.EndPass();
    }

    void DecalPass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        for (Array<Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount>, 2>& byFormat : _pipelines) {
            for (Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount>& pipelines : byFormat) {
                for (IntrusivePtr<IGpuPipeline>& pipeline : pipelines) {
                    RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
                }
            }
        }
    }

    void DecalPass::Reset() {
        _pipelines = {};
        _corners = {};
        _indices = {};
    }

}  // namespace BECore
