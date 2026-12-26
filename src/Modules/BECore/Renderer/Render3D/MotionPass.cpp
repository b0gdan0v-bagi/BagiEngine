#include "MotionPass.h"

#include <BECore/Renderer/Gpu/PipelineRemake.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FullScreenPass.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>

namespace BECore {

    namespace {

        template <typename T>
        Span<const std::byte> BytesOf(Span<const T> values) {
            return {reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(T)};
        }

    }  // namespace

    PipelineDesc MotionPass::MakeCameraPipelineDesc() {
        return MakeFullScreenPipelineDesc(PoolString(ShaderIds::cameraMotion), sizeof(CameraMotionConstants), ColorFormat::Rgba16Float, BlendMode::Alpha);
    }

    PipelineDesc MotionPass::MakeObjectPipelineDesc(bool skinned) {
        PipelineDesc desc;
        desc.shader = skinned ? PoolString(ShaderIds::objectMotionSkinned) : PoolString(ShaderIds::objectMotion);
        desc.colorFormat = ColorFormat::Rgba16Float;
        desc.vertexLayout = skinned ? MakeSkinnedVertex3DLayout() : MakeVertex3DLayout();
        desc.instanceLayout = MakeMotionInstanceLayout();
        desc.cullMode = CullMode::Back;
        // The shader tests the depth itself: the lit pass's depth is a texture here, not an attachment
        desc.depthTest = false;
        desc.depthWrite = false;
        desc.frameConstantsSize = sizeof(ObjectMotionConstants);
        desc.storageStride = skinned ? kJointStorageStride : 0;
        desc.debugName = desc.shader;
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

    std::expected<void, String> MotionPass::PrepareObjects(IGpuDevice& device, const MotionBatches& moved) {
        _instances = {};
        _joints = {};
        std::expected<void, String> prepared;
        for (const MotionBatch& draw : moved.Draws()) {
            IntrusivePtr<IGpuPipeline>& pipeline = _objectPipelines[ObjectPipelineIndex(draw)];
            if (pipeline) {
                continue;
            }
            PipelineDesc desc = MakeObjectPipelineDesc(draw.skinned);
            if (draw.doubleSided) {
                desc.cullMode = CullMode::None;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            if (!made) {
                prepared = std::unexpected(Format("MotionPass: the pipeline {} was refused: {}", desc.shader.ToStringView(), made.error()));
                continue;
            }
            pipeline = std::move(*made);
        }
        if (!moved.Instances().empty()) {
            _instances = device.AddFrameInstances(BytesOf(moved.Instances()), sizeof(MotionInstanceData));
        }
        if (!moved.Joints().empty()) {
            _joints = device.AddFrameStorage(BytesOf(moved.Joints()), kJointStorageStride);
        }
        return prepared;
    }

    void MotionPass::Record(IGpuDevice& device, const SceneDepth& depth, const CameraView& current, const CameraView& previous, const MotionBatches& moved) {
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
        SetFrameConstants(device, CameraMotionConstants{PreviousFromView(current, previous), camera});
        DrawFullScreenTriangle(device, _target->GetWidth(), _target->GetHeight());

        if (!_instances.Empty()) {
            const Mat4 drawn = current.ViewProjection();
            const ObjectMotionConstants constants{drawn, drawn, previous.ViewProjection(), camera};
            if (!_joints.Empty()) {
                device.SetFrameStorage(_joints);
            }
            for (const MotionBatch& draw : moved.Draws()) {
                const IntrusivePtr<IGpuPipeline>& pipeline = _objectPipelines[ObjectPipelineIndex(draw)];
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
        device.EndPass();
    }

    void MotionPass::FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision) {
        RemakeIfShaderReplaced(device, library, seenRevision, _cameraPipeline);
        for (IntrusivePtr<IGpuPipeline>& pipeline : _objectPipelines) {
            RemakeIfShaderReplaced(device, library, seenRevision, pipeline);
        }
    }

}  // namespace BECore
