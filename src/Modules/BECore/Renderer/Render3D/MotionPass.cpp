#include "MotionPass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        /// Of the textures of the MotionReactive shaders
        constexpr uint32_t kReactiveImageSlot = 0;
        constexpr uint32_t kReactiveDepthSlot = 1;

        template <typename T>
        Span<const std::byte> BytesOf(Span<const T> values) {
            return {reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(T)};
        }

        /// Fills @p pipeline from @p desc when it is empty, culling nothing for a double sided draw. A refusal is left in @p error
        void Make(IGpuDevice& device, PipelineDesc desc, bool doubleSided, IntrusivePtr<IGpuPipeline>& pipeline, std::expected<void, String>& error) {
            if (pipeline) {
                return;
            }
            if (doubleSided) {
                desc.cullMode = CullMode::None;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                error = std::unexpected(Format("MotionPass: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
                return;
            }
            pipeline = std::move(*made);
        }

        bool SameWind(const WindConstants& first, const WindConstants& second) {
            return first.wind == second.wind && first.windPhase == second.windPhase;
        }

        /// The see-through instances of @p draw, which are its last ones; none for a count of 0
        InstanceBatch TranslucentPart(const InstanceBatch& draw, uint32_t translucentBegin) {
            InstanceBatch part = draw;
            const uint32_t end = draw.firstInstance + draw.instanceCount;
            part.firstInstance = std::max(draw.firstInstance, translucentBegin);
            part.instanceCount = end > part.firstInstance ? end - part.firstInstance : 0;
            return part;
        }

        /// A description of a pipeline that draws geometry again into the motion target; the shader tests the depth itself, as the lit pass's
        /// depth is a texture here and no attachment
        PipelineDesc MakeRedrawPipelineDesc(PoolString shader, VertexLayout vertices, VertexLayout instances, uint32_t frameConstantsSize) {
            PipelineDesc desc;
            desc.shader = shader;
            desc.colorFormat = ColorFormat::Rgba16Float;
            desc.vertexLayout = vertices;
            desc.instanceLayout = instances;
            desc.cullMode = CullMode::Back;
            desc.depthTest = false;
            desc.depthWrite = false;
            desc.frameConstantsSize = frameConstantsSize;
            desc.debugName = shader;
            return desc;
        }

    }  // namespace

    PipelineDesc MotionPass::MakeCameraPipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::cameraMotion), sizeof(CameraMotionConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    PipelineDesc MotionPass::MakeObjectPipelineDesc(bool skinned) {
        PipelineDesc desc = MakeRedrawPipelineDesc(skinned ? PoolString(ShaderIds::objectMotionSkinned) : PoolString(ShaderIds::objectMotion),
                                                   skinned ? MakeSkinnedVertex3DLayout() : MakeVertex3DLayout(), MakeMotionInstanceLayout(), sizeof(ObjectMotionConstants));
        desc.storageStride = skinned ? kJointStorageStride : 0;
        return desc;
    }

    PipelineDesc MotionPass::MakeWindPipelineDesc() {
        return MakeRedrawPipelineDesc(PoolString(ShaderIds::objectMotionWind), MakeVertex3DLayout(), MakeInstanceDataLayout(), sizeof(WindMotionConstants));
    }

    PipelineDesc MotionPass::MakeReactivePipelineDesc(bool skinned) {
        PipelineDesc desc = MakeRedrawPipelineDesc(skinned ? PoolString(ShaderIds::motionReactiveSkinned) : PoolString(ShaderIds::motionReactive),
                                                   skinned ? MakeSkinnedVertex3DLayout() : MakeVertex3DLayout(), MakeInstanceDataLayout(), sizeof(ReactiveMotionConstants));
        desc.blend = BlendMode::Add;
        desc.storageStride = skinned ? kJointStorageStride : 0;
        return desc;
    }

    PipelineDesc MotionPass::MakeReactiveBillboardPipelineDesc() {
        PipelineDesc desc = MakeRedrawPipelineDesc(PoolString(ShaderIds::motionReactiveBillboard), MakeBillboardCornerLayout(), MakeBillboardInstanceLayout(), sizeof(ReactiveMotionConstants));
        desc.cullMode = CullMode::None;
        desc.blend = BlendMode::Add;
        return desc;
    }

    std::expected<void, String> MotionPass::Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height) {
        if (!_cameraPipeline) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(MakeCameraPipelineDesc());
            if (!made) {
                return std::unexpected(Format("MotionPass: the pipeline {} was refused: {}", MakeCameraPipelineDesc().shader.ToStringView(), made.error()));
            }
            _cameraPipeline = std::move(*made);
        }
        if (!_target || _target->GetWidth() != width || _target->GetHeight() != height) {
            _target = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
            if (!_target) {
                return std::unexpected(Format("MotionPass: no float target of {} x {}", width, height));
            }
        }
        return {};
    }

    std::expected<void, String> MotionPass::PrepareObjects(IGpuDevice& device, const MotionBatches& moved, const MotionGeometry& geometry) {
        _instances = {};
        _joints = {};
        std::expected<void, String> prepared;
        for (const MotionBatch& draw : moved.Draws()) {
            Make(device, MakeObjectPipelineDesc(draw.skinned), draw.doubleSided, _objectPipelines[ObjectPipelineIndex(draw.skinned, draw.doubleSided)], prepared);
        }
        if (!SameWind(geometry.wind, geometry.previousWind)) {
            for (const InstanceSetDraw& draw : geometry.setDraws) {
                if (draw.bends) {
                    const bool doubleSided = geometry.setBindings[draw.set].doubleSided;
                    Make(device, MakeWindPipelineDesc(), doubleSided, _windPipelines[doubleSided ? 1 : 0], prepared);
                }
            }
        }
        for (const InstanceBatch& draw : geometry.litDraws) {
            if (TranslucentPart(draw, geometry.translucentBegin).instanceCount != 0) {
                Make(device, MakeReactivePipelineDesc(draw.skinned), draw.doubleSided, _reactivePipelines[ObjectPipelineIndex(draw.skinned, draw.doubleSided)], prepared);
            }
        }
        if (!geometry.billboards.empty()) {
            Make(device, MakeReactiveBillboardPipelineDesc(), false, _billboardPipeline, prepared);
        }
        if (!moved.Instances().empty()) {
            _instances = device.AddFrameInstances(BytesOf(moved.Instances()), sizeof(MotionInstanceData));
        }
        if (!moved.Joints().empty()) {
            _joints = device.AddFrameStorage(BytesOf(moved.Joints()), kJointStorageStride);
        }
        return prepared;
    }

    void MotionPass::Record(IGpuDevice& device, const SceneDepth& depth, const CameraView& current, const CameraView& previous, const MotionBatches& moved, const MotionGeometry& geometry,
                            const Vec2& jitter) {
        ASSERT(_target && _cameraPipeline, "Record() follows a successful Prepare()");
        PassDesc pass;
        pass.target = _target.Get();
        pass.colorLoadOp = PassLoadOp::Clear;
        pass.clearColor = kIntermediateClear;
        pass.debugName = ShaderIds::cameraMotion;
        device.BeginPass(pass);
        device.SetPipeline(*_cameraPipeline);
        device.SetDepthTexture(0, *depth.texture);
        const Vec2 texelSize{1.0f / static_cast<float>(depth.texture->GetWidth()), 1.0f / static_cast<float>(depth.texture->GetHeight())};
        const SceneDepthConstants camera{depth.nearPlane, depth.farPlane, depth.tanHalfFovY, depth.aspect, texelSize, {}};
        SetFrameConstants(device, CameraMotionConstants{PreviousFromView(current, previous), camera, Vec4{jitter.x, jitter.y, 0.0f, 0.0f}});
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());

        const Mat4 unjittered = current.ViewProjection();
        // What is drawn again has to lie where the lit pass drew it, or it would fail the depth test of its shader
        const Mat4 drawn = JitteredProjection(unjittered, jitter);
        const ObjectMotionConstants constants{drawn, unjittered, previous.ViewProjection(), camera};
        DrawMoved(device, depth, constants, moved);
        DrawBent(device, depth, constants, geometry);
        DrawReactive(device, depth, ReactiveMotionConstants{drawn, camera, Vec4{geometry.cameraRight, 0.0f}, Vec4{geometry.cameraUp, 0.0f}}, geometry);
        device.EndPass();
    }

    void MotionPass::DrawMoved(IGpuDevice& device, const SceneDepth& depth, const ObjectMotionConstants& constants, const MotionBatches& moved) {
        if (_instances.Empty()) {
            return;
        }
        if (!_joints.Empty()) {
            device.SetFrameStorage(_joints);
        }
        for (const MotionBatch& draw : moved.Draws()) {
            const IntrusivePtr<IGpuPipeline>& pipeline = _objectPipelines[ObjectPipelineIndex(draw.skinned, draw.doubleSided)];
            // Without memory for the joint matrices a skinned mesh has no pose to be drawn in
            if (!pipeline || (draw.skinned && _joints.Empty())) {
                continue;
            }
            device.SetPipeline(*pipeline);
            device.SetDepthTexture(0, *depth.texture);
            SetFrameConstants(device, constants);
            device.SetVertexBuffer(draw.mesh->GetVertexBuffer());
            device.SetIndexBuffer(draw.mesh->GetIndexBuffer(), Mesh::GetIndexType());
            device.SetFrameInstances(_instances, draw.firstInstance);
            device.DrawIndexedInstanced(draw.mesh->IndexCount(), 0, 0, draw.instanceCount);
        }
    }

    void MotionPass::DrawBent(IGpuDevice& device, const SceneDepth& depth, const ObjectMotionConstants& constants, const MotionGeometry& geometry) {
        if (SameWind(geometry.wind, geometry.previousWind)) {
            return;
        }
        const WindMotionConstants windConstants{constants, geometry.wind.wind, geometry.wind.windPhase, geometry.previousWind.wind, geometry.previousWind.windPhase};
        for (const InstanceSetDraw& draw : geometry.setDraws) {
            if (!draw.bends) {
                continue;
            }
            const IntrusivePtr<IGpuPipeline>& pipeline = _windPipelines[geometry.setBindings[draw.set].doubleSided ? 1 : 0];
            if (!pipeline) {
                continue;
            }
            const InstanceSet& set = geometry.sets[draw.set];
            device.SetPipeline(*pipeline);
            device.SetDepthTexture(0, *depth.texture);
            SetFrameConstants(device, windConstants);
            device.SetVertexBuffer(set.mesh->GetVertexBuffer());
            device.SetIndexBuffer(set.mesh->GetIndexBuffer(), Mesh::GetIndexType());
            device.SetInstanceBuffer(*set.instances, sizeof(InstanceData), draw.firstInstance);
            device.DrawIndexedInstanced(set.mesh->IndexCount(), 0, 0, draw.instanceCount);
        }
    }

    void MotionPass::DrawReactive(IGpuDevice& device, const SceneDepth& depth, const ReactiveMotionConstants& constants, const MotionGeometry& geometry) {
        if (!geometry.instances.Empty()) {
            if (!geometry.joints.Empty()) {
                device.SetFrameStorage(geometry.joints);
            }
            for (const InstanceBatch& draw : geometry.litDraws) {
                const InstanceBatch part = TranslucentPart(draw, geometry.translucentBegin);
                const IntrusivePtr<IGpuPipeline>& pipeline = _reactivePipelines[ObjectPipelineIndex(draw.skinned, draw.doubleSided)];
                if (part.instanceCount == 0 || !pipeline || (draw.skinned && geometry.joints.Empty())) {
                    continue;
                }
                device.SetPipeline(*pipeline);
                device.SetTexture(kReactiveImageSlot, draw.texture != nullptr ? *draw.texture : *geometry.white, TextureSampling{.wrap = draw.wraps.baseColor});
                device.SetDepthTexture(kReactiveDepthSlot, *depth.texture);
                SetFrameConstants(device, constants);
                device.SetVertexBuffer(draw.mesh->GetVertexBuffer());
                device.SetIndexBuffer(draw.mesh->GetIndexBuffer(), Mesh::GetIndexType());
                device.SetFrameInstances(geometry.instances, part.firstInstance);
                device.DrawIndexedInstanced(draw.mesh->IndexCount(), 0, 0, part.instanceCount);
            }
        }
        if (geometry.billboardInstances.Empty() || !_billboardPipeline) {
            return;
        }
        for (const BillboardDraw& draw : geometry.billboards) {
            device.SetPipeline(*_billboardPipeline);
            device.SetTexture(kReactiveImageSlot, draw.texture != nullptr ? *draw.texture : *geometry.white);
            device.SetDepthTexture(kReactiveDepthSlot, *depth.texture);
            SetFrameConstants(device, constants);
            device.SetVertexBuffer(*geometry.billboardCorners);
            device.SetIndexBuffer(*geometry.billboardIndices, IndexType::Uint16);
            device.SetFrameInstances(geometry.billboardInstances, draw.firstInstance);
            device.DrawIndexedInstanced(static_cast<uint32_t>(kBillboardIndices.size()), 0, 0, draw.instanceCount);
        }
    }

    void MotionPass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        RemakeIfShaderReplaced(device, library, seenRevision, _cameraPipeline);
        for (IntrusivePtr<IGpuPipeline>& pipeline : _objectPipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
        for (IntrusivePtr<IGpuPipeline>& pipeline : _windPipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
        for (IntrusivePtr<IGpuPipeline>& pipeline : _reactivePipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
        RemakeIfShaderReplaced(device, library, seenRevision, _billboardPipeline);
    }

}  // namespace BECore
