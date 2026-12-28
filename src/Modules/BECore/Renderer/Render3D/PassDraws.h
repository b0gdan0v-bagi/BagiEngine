#pragma once

// The draw loops that the lit pass and the depth passes of Renderer3D share; internal to Render3D

#include <BECore/Renderer/Gpu/GpuBytes.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/Render3D/FrameCosts.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/InstanceSetDraws.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The slot of the base colour in every pipeline of a mesh
    inline constexpr uint32_t kLitTextureSlot = 0;

    /// Sets the pipeline of the draws of a pass, and with it the Frame block, which a change of pipeline drops
    class PassPipeline {
    public:
        PassPipeline(IGpuDevice& device, Span<const std::byte> frameConstants) : _device(device), _frameConstants(frameConstants) {}

        void Use(IGpuPipeline& pipeline) {
            if (_bound == &pipeline) {
                return;
            }
            _device.SetPipeline(pipeline);
            // A pipeline reads the front of the block: without shadows or local lights a shorter one
            _device.SetConstants(ConstantsSlot::Frame, _frameConstants.first(pipeline.GetDesc().frameConstantsSize));
            _bound = &pipeline;
        }

        /// For the next pass, in which nothing is bound yet
        void Restart() {
            _bound = nullptr;
        }

    private:
        IGpuDevice& _device;
        Span<const std::byte> _frameConstants;
        const IGpuPipeline* _bound = nullptr;
    };

    /// The @p cut of DrawBatches() for a pass that draws nothing between its instances
    inline constexpr auto kDrawUncut = [](const InstanceBatch&, const auto&) {};
    /// The @p part of DrawBatches() for a pass that draws all of each batch
    inline constexpr auto kWholeBatch = [](const InstanceBatch& draw) { return InstanceRange{draw.firstInstance, draw.firstInstance + draw.instanceCount}; };
    /// The @p takes of DrawSetGroups() for a pass that draws every group
    inline constexpr auto kEveryGroup = [](const InstanceSetDraw&) { return true; };

    /// One instanced draw per batch of @p draws over @p instances and, for the skinned ones, @p joints; @p bind sets what a batch needs
    /// besides its mesh and instances. @p cut may split a batch to draw something else inside it: it is given the batch and a function that
    /// draws what is left of it up to an instance of @p instances, after which it may change the state of the pass. @p part says which of
    /// the instances of a batch this pass draws, none for an empty range. @p costs, when not null, counts each draw into @p pass
    template <typename Bind, typename Cut, typename Part>
    void DrawBatches(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceBatch> draws, Bind bind, Cut cut, Part part, FrameCosts* costs,
                     FrameCostPass pass) {
        if (instances.Empty()) {
            return;
        }
        if (!joints.Empty()) {
            device.SetFrameStorage(joints);
        }
        for (const InstanceBatch& draw : draws) {
            // Without memory for the joint matrices a skinned mesh has no pose to be drawn in
            if (draw.skinned && joints.Empty()) {
                continue;
            }
            const InstanceRange range = part(draw);
            uint32_t first = range.first;
            const auto drawUpTo = [&](uint32_t end) {
                if (end <= first) {
                    return;
                }
                bind(draw);
                device.SetVertexBuffer(draw.mesh->GetVertexBuffer());
                device.SetIndexBuffer(draw.mesh->GetIndexBuffer(), Mesh::GetIndexType());
                device.SetFrameInstances(instances, first);
                device.DrawIndexedInstanced(draw.mesh->IndexCount(), 0, 0, end - first);
                if (costs != nullptr) {
                    costs->CountBatch(pass, draw, first, end - first);
                }
                first = end;
            };
            cut(draw, drawUpTo);
            drawUpTo(range.end);
        }
    }

    /// One instanced draw per group of @p draws from the buffers of @p sets; @p bind sets what a set needs besides its mesh and instances,
    /// once for the groups of one set, given the first draw of it. A group @p takes says no to is not this pass's. @p costs and @p pass as
    /// for DrawBatches()
    template <typename Bind, typename Takes>
    void DrawSetGroups(IGpuDevice& device, Span<const InstanceSet> sets, Span<const InstanceSetDraw> draws, Bind bind, Takes takes, FrameCosts* costs, FrameCostPass pass) {
        const InstanceSet* bound = nullptr;
        for (const InstanceSetDraw& draw : draws) {
            if (!takes(draw)) {
                continue;
            }
            const InstanceSet& set = sets[draw.set];
            if (&set != bound) {
                bind(draw);
                device.SetVertexBuffer(set.mesh->GetVertexBuffer());
                device.SetIndexBuffer(set.mesh->GetIndexBuffer(), Mesh::GetIndexType());
                bound = &set;
            }
            device.SetInstanceBuffer(*set.instances, sizeof(InstanceData), draw.firstInstance);
            device.DrawIndexedInstanced(set.mesh->IndexCount(), 0, 0, draw.instanceCount);
            if (costs != nullptr) {
                costs->CountSet(pass, draw, *set.mesh);
            }
        }
    }

    /// The Draw block of a fading set, whose pipeline is bound already
    inline void SetFadeConstants(IGpuDevice& device, const Vec3& cameraPosition, const LodFadeBorders& borders) {
        const LodFadeConstants constants = MakeLodFadeConstants(cameraPosition, borders);
        device.SetConstants(ConstantsSlot::Draw, ByteSpanOf(constants));
    }

}  // namespace BECore
