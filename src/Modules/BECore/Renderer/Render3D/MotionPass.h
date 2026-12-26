#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/MotionBatches.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /**
     * @brief The pass after the lit one that writes the motion vector of each pixel into a target of the picture's size
     *
     * The target is `Rgba16Float`: r, g the UV of this picture minus that of the previous one (u right, v down from the top), b 0, a 1.
     * The camera's motion is written first, then what MotionBatches gathered is drawn over it.
     *
     * Knows no scene: Renderer3D says which two cameras and what moved. Owns the target and the pipelines; both are made only when missing or when the size
     * changed. Main thread, with the device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class MotionPass {
    public:
        /**
         * @brief Makes or keeps the pipeline and the target of @p width x @p height
         *
         * @return why the pass cannot run: a pipeline or a target the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height);

        /// Valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& Target() const {
            return *_target;
        }

        /// Makes the pipelines the draws of @p moved need and adds their instances and poses to the frame, so that Record() makes nothing.
        /// An error says why the device refused a pipeline; Record() leaves out the draws that need it
        [[nodiscard]] std::expected<void, String> PrepareObjects(IGpuDevice& device, const MotionBatches& moved);

        /// Records the pass: the motion of the surfaces of @p depth, which the lit pass wrote at the size of the last Prepare() as @p current saw
        /// them, since @p previous; over it the instances of @p moved, which PrepareObjects() took. Valid after a successful Prepare() and a
        /// PrepareObjects() of @p moved
        void Record(IGpuDevice& device, const SceneDepth& depth, const CameraView& current, const CameraView& previous, const MotionBatches& moved);

        /// Lets go of the target, keeps the pipelines
        void Release() {
            _target = {};
        }

        /// Makes the pipelines of a shader replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the target and the pipelines
        void Reset() {
            _target = {};
            _cameraPipeline = {};
            _objectPipelines = {};
        }

        /// The description of the pipeline that writes the camera's motion (the shader `CameraMotion`): a full-screen triangle into
        /// `Rgba16Float`, no depth
        [[nodiscard]] static PipelineDesc MakeCameraPipelineDesc();

        /// The description of the pipeline that draws what moved (the shader `ObjectMotion`, with @p skinned `ObjectMotionSkinned`) over the
        /// camera's motion, culling back faces
        [[nodiscard]] static PipelineDesc MakeObjectPipelineDesc(bool skinned);

    private:
        static constexpr size_t kObjectPipelineCount = 4;  ///< static or skinned, culled or not

        [[nodiscard]] static size_t ObjectPipelineIndex(const MotionBatch& draw) {
            return (draw.skinned ? 2u : 0u) + (draw.doubleSided ? 1u : 0u);
        }

        IntrusivePtr<IGpuPipeline> _cameraPipeline;
        Array<IntrusivePtr<IGpuPipeline>, kObjectPipelineCount> _objectPipelines;
        GpuFrameInstances _instances;  ///< of PrepareObjects()
        GpuFrameStorage _joints;       ///< of PrepareObjects()
        IntrusivePtr<IRenderTarget> _target;
    };

}  // namespace BECore
