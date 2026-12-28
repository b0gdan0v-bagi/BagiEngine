#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/BloomChain.h>
#include <BECore/Renderer/Render3D/DepthOfFieldChain.h>
#include <BECore/Renderer/Render3D/LdrChain.h>
#include <BECore/Renderer/Render3D/MotionBlurChain.h>
#include <BECore/Renderer/Render3D/OptionalStep.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Renderer/Render3D/TemporalChain.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /**
     * @brief The passes that follow the 3D picture once it is drawn into a float target: the temporal anti-aliasing, which replaces that target's
     * picture with its blend with the pictures before it, the depth of field, which blends into the target, the motion blur, which writes a
     * target of its own that the steps after it read in that one's place, the bloom, which adds into it, the tonemap, which writes the output
     * (or, when an LDR step is on, the first target of the LdrChain), and the LDR steps after it.
     *
     * With `PostSettings::view` another than the picture, one pass that draws that view of the lit pass's depth or of the motion vectors
     * replaces all of those.
     *
     * Knows no scene: Renderer3D draws its lit pass into ColorTarget() and then calls Resolve(). Owns the target (the picture's size, made again
     * when that changes), one pipeline per operator and per view it has been asked for and the chains of the steps. Main thread, with the device of Prepare(); call Reset() before
     * the renderer is destroyed.
     */
    class PostChain {
    public:
        /**
         * @brief Makes or keeps the HDR target of the picture's size, the pipeline of @p settings.tonemap and the steps @p settings asks for
         *
         * A step that is on and cannot be made is one warning for a run of such frames (OptionalStep) and the picture is drawn without it;
         * TemporalActive() and MotionBlurActive() say so, so that no camera is jittered and no motion vectors are made for it.
         *
         * A step that is off lets go of its targets and keeps its pipelines.
         *
         * A `settings.view` other than the picture makes the pipeline of that view and switches every step off; a pipeline the device refuses
         * is a warning of the same kind and the picture is drawn as without the view.
         *
         * @return why the chain cannot run: a device without ColorFormat::Rgba16Float, no tonemap or an exposure not above 0 in @p settings, no
         * size, a target or a pipeline the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings);

        /// The target the lit pass draws into; valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& ColorTarget() const {
            return *_target;
        }

        /// The view the last Prepare() can draw: PostSettings::view, or the picture when the device refused the view's pipeline
        [[nodiscard]] PostView View() const {
            return _view;
        }

        /// Whether the last Prepare() can anti-alias: then the picture is to be drawn jittered and Resolve() given a TemporalInput
        [[nodiscard]] bool TemporalActive() const {
            return _taaStep.IsActive();
        }

        /// Whether the last Prepare() can blur by the motion: then Resolve() is to be given the motion vectors and the moment's interval
        [[nodiscard]] bool MotionBlurActive() const {
            return _motionBlurStep.IsActive();
        }

        /// TemporalChain::Advance(): which picture Resolve() anti-aliases next. Returns whether the depth of the last one is the previous one now
        bool AdvanceTemporal(TemporalStep step, const Vec2& jitter, bool changed) {
            return _temporal.Advance(step, jitter, changed);
        }

        /// The picture drawn next is not anti-aliased: forgets the history
        void DropTemporal() {
            _temporal.Drop();
        }

        /// TemporalChain::NeedsFrames()
        [[nodiscard]] bool NeedsTemporalFrames() const {
            return _temporal.NeedsFrames();
        }

        /**
         * @brief Records the temporal anti-aliasing of ColorTarget(), then the depth of field passes that blend into it, the motion blur passes
         * and the bloom passes (each when the last Prepare() made it), the pass that draws the tonemapped picture over the whole target and the passes of the LDR steps (the same)
         *
         * @p outputPass says where the last pass writes (`target`, `clearColor`; the caller's `colorLoadOp` and `depth` are not read: the pass clears,
         * since a triangle that covers the target replaces it, and has no depth). With LDR steps the tonemap pass writes the LdrChain's first target
         * instead, cleared to black. After the pass of ColorTarget(), and valid after a successful Prepare().
         *
         * @p depth is what the pass of ColorTarget() wrote its depth into, with the camera's projection. It is read by a view the last
         * Prepare() made, which is then the one pass recorded, and by the depth of field and the motion blur; without it none of them is drawn.
         *
         * @p motion is the target of the MotionPass of this picture, or null without one: the view PostView::Motion shows it, and without it the
         * picture is drawn in the view's place. The motion blur smears by it, and without it the picture is sharp.
         *
         * @p temporal is what the anti-aliasing reads besides, after AdvanceTemporal(); it runs only with it, a depth and a motion target.
         *
         * @p interval is the seconds from the previous moment to the one drawn, which the motion blur takes as MakeMotionBlurShutter() says
         * (0: nothing says them).
         */
        void Resolve(IGpuDevice& device, const PassDesc& outputPass, const SceneDepth* depth = nullptr, IRenderTarget* motion = nullptr, const TemporalInput* temporal = nullptr,
                     float interval = 0.0f);

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the target and of what the chains of the steps hold for a picture, the history too; the pipelines stay. For a picture drawn
        /// without the chain, after which Resolve() is not valid until the next successful Prepare()
        void ReleaseTargets();

        /// ReleaseTargets() and the pipelines
        void Reset();

        /// The description of the pipeline that draws the tonemap @p tonemap (not None): the output's format, no depth, a full-screen triangle
        [[nodiscard]] static PipelineDesc MakeTonemapPipelineDesc(Tonemap tonemap);

        /// The description of the pipeline that draws the view @p view (not Picture): as MakeTonemapPipelineDesc()
        [[nodiscard]] static PipelineDesc MakeViewPipelineDesc(PostView view);

    private:
        /// Makes each step that @p settings asks for and lets the others go; never fails the chain
        void PrepareSteps(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings);

        /// Makes the pipeline of @p view and says in _view whether Resolve() may draw it; never fails the chain
        void PrepareView(IGpuDevice& device, PostView view);

        /// The pass that draws _view over the target of @p outputPass: of @p motion for the motion view, else of @p depth
        void DrawView(IGpuDevice& device, const PassDesc& outputPass, const SceneDepth* depth, IRenderTarget* motion);

        static constexpr size_t kOperatorCount = 2;  ///< Aces and Agx
        static constexpr size_t kViewCount = 3;      ///< Depth, Normals and Motion

        IntrusivePtr<IRenderTarget> _target;
        Array<IntrusivePtr<IGpuPipeline>, kOperatorCount> _pipelines;  ///< by operator, the one after None first
        Array<IntrusivePtr<IGpuPipeline>, kViewCount> _viewPipelines;  ///< by view, the one after Picture first
        Tonemap _tonemap = Tonemap::None;
        PostView _view = PostView::Picture;  ///< the view the last Prepare() can draw
        bool _viewFailureReported = false;   ///< until the view is drawn or off again
        float _exposure = 1.0f;
        BloomChain _bloom;
        OptionalStep _bloomStep;
        LdrChain _ldr;
        OptionalStep _ldrStep;  ///< active: the tonemap writes the chain's first target
        DepthOfFieldChain _depthOfField;
        OptionalStep _depthOfFieldStep;
        MotionBlurChain _motionBlur;
        OptionalStep _motionBlurStep;
        TemporalChain _temporal;
        OptionalStep _taaStep;
    };

}  // namespace BECore
