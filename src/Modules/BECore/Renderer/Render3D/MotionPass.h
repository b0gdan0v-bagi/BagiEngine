#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/BillboardBatches.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSetDraws.h>
#include <BECore/Renderer/Render3D/MotionBatches.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /**
     * @brief What MotionPass draws again of the lit pass's geometry, besides the moved instances of MotionBatches
     *
     * The spans and pointers are the caller's and are read by PrepareObjects() and Record(). The blocks of the frame (`instances`, `joints`,
     * `billboardInstances`) may be filled between the two.
     */
    struct MotionGeometry {
        Span<const InstanceSet> sets;
        Span<const InstanceSetDraw> setDraws;   ///< of the picture; those that bend are drawn while the wind moves them
        Span<const InstanceBatch> setBindings;  ///< InstanceSetDraws::Bindings()
        WindConstants wind;                     ///< of this picture
        WindConstants previousWind;             ///< of the previous moment
        Span<const InstanceBatch> litDraws;     ///< the see-through instances, from `translucentBegin` on, are reactive
        uint32_t translucentBegin = 0;
        GpuFrameInstances instances;           ///< InstanceData of the lit draws
        GpuFrameStorage joints;                ///< of the lit draws
        Span<const BillboardDraw> billboards;  ///< all of them are reactive
        GpuFrameInstances billboardInstances;
        IGpuBuffer* billboardCorners = nullptr;  ///< with `billboardIndices`, set when there is a billboard draw
        IGpuBuffer* billboardIndices = nullptr;
        Vec3 cameraRight;  ///< what the billboards are laid out along
        Vec3 cameraUp;
        ITexture* white = nullptr;  ///< stands in for a draw without a texture
    };

    /**
     * @brief The pass after the lit one that writes the motion vector of each pixel into a target of the picture's size
     *
     * The target is `Rgba16Float`: r, g the UV of this picture minus that of the previous one (u right, v down from the top), b the
     * reactive share (0 or more; 1 and above is all of it), a 1. The camera's motion is written first, then what MotionBatches gathered and the
     * instance sets the wind moves are drawn over it, then the see-through instances and the billboards add their coverage to b. What is drawn
     * again drops the faces its draw says (InstanceBatches::CullOf()), whatever the Make...PipelineDesc() functions name.
     *
     * Knows no scene: Renderer3D says which two cameras, what moved and what else to draw. Owns the target and the pipelines; both are made only when missing or when the size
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

        /// Makes the pipelines the draws of @p moved and of @p geometry need and adds the instances and poses of @p moved to the frame, so that
        /// Record() makes nothing. An error says why the device refused a pipeline; Record() leaves out the draws that need it
        [[nodiscard]] std::expected<void, String> PrepareObjects(IGpuDevice& device, const MotionBatches& moved, const MotionGeometry& geometry);

        /// Records the pass: the motion of the surfaces of @p depth, which the lit pass wrote at the size of the last Prepare() as @p current saw
        /// them, since @p previous; over it the instances of @p moved and of @p geometry, which PrepareObjects() took. Valid after a successful
        /// Prepare() and a PrepareObjects() of both. @p jitter is how far the lit pass drew from where @p current sees, as JitteredProjection()
        /// takes it; the motion is without it
        void Record(IGpuDevice& device, const SceneDepth& depth, const CameraView& current, const CameraView& previous, const MotionBatches& moved, const MotionGeometry& geometry,
                    const Vec2& jitter = {});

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
            _windPipelines = {};
            _reactivePipelines = {};
            _billboardPipeline = {};
        }

        /// The description of the pipeline that writes the camera's motion (the shader `CameraMotion`): a full-screen triangle into
        /// `Rgba16Float`, no depth
        [[nodiscard]] static PipelineDesc MakeCameraPipelineDesc();

        /// The description of the pipeline that draws what moved (the shader `ObjectMotion`, with @p skinned `ObjectMotionSkinned`) over the
        /// camera's motion, culling back faces
        [[nodiscard]] static PipelineDesc MakeObjectPipelineDesc(bool skinned);

        /// The description of the pipeline that draws the bending instance sets (the shader `ObjectMotionWind`), culling back faces
        [[nodiscard]] static PipelineDesc MakeWindPipelineDesc();

        /// The description of the pipeline that adds the reactive share of see-through instances (the shader `MotionReactive`, with @p skinned
        /// `MotionReactiveSkinned`), culling back faces
        [[nodiscard]] static PipelineDesc MakeReactivePipelineDesc(bool skinned);

        /// The description of the pipeline that adds the reactive share of billboards (the shader `MotionReactiveBillboard`)
        [[nodiscard]] static PipelineDesc MakeReactiveBillboardPipelineDesc();

    private:
        static constexpr size_t kObjectPipelineCount = 2 * EnumUtils<CullMode>::Count();  ///< static or skinned, per cull mode

        [[nodiscard]] static size_t ObjectPipelineIndex(bool skinned, CullMode cull) {
            return (skinned ? EnumUtils<CullMode>::Count() : 0u) + static_cast<size_t>(cull);
        }

        void DrawMoved(IGpuDevice& device, const SceneDepth& depth, const ObjectMotionConstants& constants, const MotionBatches& moved);
        void DrawBent(IGpuDevice& device, const SceneDepth& depth, const ObjectMotionConstants& constants, const MotionGeometry& geometry);
        void DrawReactive(IGpuDevice& device, const SceneDepth& depth, const ReactiveMotionConstants& constants, const MotionGeometry& geometry);

        IntrusivePtr<IGpuPipeline> _cameraPipeline;
        Array<IntrusivePtr<IGpuPipeline>, kObjectPipelineCount> _objectPipelines;
        Array<IntrusivePtr<IGpuPipeline>, EnumUtils<CullMode>::Count()> _windPipelines;  ///< per cull mode
        Array<IntrusivePtr<IGpuPipeline>, kObjectPipelineCount> _reactivePipelines;
        IntrusivePtr<IGpuPipeline> _billboardPipeline;
        GpuFrameInstances _instances;  ///< of PrepareObjects()
        GpuFrameStorage _joints;       ///< of PrepareObjects()
        IntrusivePtr<IRenderTarget> _target;
    };

}  // namespace BECore
