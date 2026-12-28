#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/MotionHistory.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// One instanced draw of moved instances: a run of MotionBatches::Instances()
    struct MotionBatch {
        Mesh* mesh = nullptr;
        CullMode cull = CullMode::Back;  ///< InstanceBatches::CullOf()
        bool skinned = false;            ///< the mesh is: its instances read Joints() from MotionInstanceData::poses on
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
    };

    /**
     * @brief The instances of a Scene3D that moved since the previous moment, as instanced draws with both places. Needs no device.
     *
     * An instance moved when it names a MeshInstance::motionId the previous moment had and its `model`, or the pose of its skinned mesh,
     * is another; a pose of another joint count is no previous one. The draws are grouped by mesh and cull mode, in the order each first
     * appears.
     */
    class MotionBatches {
    public:
        /**
         * @brief Records in @p history, whose Begin() this picture has had, every instance with a mesh and an id, and gathers those that
         * moved and are in the picture
         *
         * @param visibility empty, so that every instance is in the picture, or per instance of the list the passes that draw it
         * (kDrawnInPicture)
         */
        void Build(Span<const MeshInstance> instances, Span<const uint8_t> visibility, MotionHistory& history);

        [[nodiscard]] Span<const MotionInstanceData> Instances() const {
            return {_data.data(), _data.size()};
        }
        /// The poses of the skinned instances of Instances(), those of now and of before
        [[nodiscard]] Span<const Mat4> Joints() const {
            return {_joints.data(), _joints.size()};
        }
        [[nodiscard]] Span<const MotionBatch> Draws() const {
            return {_draws.data(), _draws.size()};
        }

    private:
        /// A moved instance before it has its place
        struct Gathered {
            uint32_t draw = 0;
            MotionInstanceData data;
        };

        /// A pose of the caller that is in `_joints` already
        struct CopiedPose {
            const Mat4* source = nullptr;
            size_t count = 0;
            uint32_t first = 0;
        };

        /// The draw of @p mesh and @p cull, added when there is none
        [[nodiscard]] uint32_t FindDraw(Mesh& mesh, CullMode cull);
        /// Where @p pose begins in `_joints`, copied there unless it is the one @p copied holds
        uint32_t CopyPose(Span<const Mat4> pose, CopiedPose& copied);

        Vector<Gathered> _gathered;
        Vector<MotionInstanceData> _data;
        Vector<Mat4> _joints;
        Vector<MotionBatch> _draws;
        uint32_t _lastDraw = 0;
    };

}  // namespace BECore
