#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/BloomChain.h>
#include <BECore/Renderer/Render3D/LdrChain.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /**
     * @brief The passes that follow the 3D picture once it is drawn into a float target: the bloom, which adds into that target, the tonemap, which writes the output
     * (or, when an LDR step is on, the first target of the LdrChain), and the LDR steps after it.
     *
     * With `PostSettings::view` another than the picture, one pass that draws that view of the lit pass's depth replaces all of those.
     *
     * Knows no scene: Renderer3D draws its lit pass into ColorTarget() and then calls Resolve(). Owns the target (the picture's size, made again
     * when that changes), one pipeline per operator and per view it has been asked for and the BloomChain. Main thread, with the device of Prepare(); call Reset() before
     * the renderer is destroyed.
     */
    class PostChain {
    public:
        /**
         * @brief Makes or keeps the HDR target of the picture's size and the pipeline of @p settings.tonemap, and the bloom of @p settings.bloom
         *
         * A bloom the BloomChain cannot make is one warning for a run of such frames and the chain goes on with the tonemap alone; a strength
         * not above 0 lets go of the bloom's targets. The same for the LDR steps of `settings.ldr`: ones the LdrChain cannot make are one warning
         * for a run of such frames and the tonemap writes the output as without them; with none on its targets are let go of.
         *
         * A `settings.view` other than the picture makes the pipeline of that view, lets go of the bloom and the LDR steps and makes neither; a
         * pipeline the device refuses is one warning for a run of such frames and the picture is drawn as without the view.
         *
         * @return why the chain cannot run: a device without ColorFormat::Rgba16Float, no tonemap or an exposure not above 0 in @p settings, no
         * size, a target or a pipeline the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings);

        /// The target the lit pass draws into; valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& ColorTarget() const {
            return *_target;
        }

        /**
         * @brief Records the bloom passes that add into ColorTarget() (when the last Prepare() made them), the pass that draws the tonemapped picture over the whole target
         * and the passes of the LDR steps (when the last Prepare() made them)
         *
         * @p outputPass says where the last pass writes (`target`, `clearColor`; the caller's `colorLoadOp` and `depth` are not read: the pass clears,
         * since a triangle that covers the target replaces it, and has no depth). With LDR steps the tonemap pass writes the LdrChain's first target
         * instead, cleared to black. After the pass of ColorTarget(), and valid after a successful Prepare().
         *
         * @p depth is what the pass of ColorTarget() wrote its depth into, with the camera's projection. It is read only for a view the last
         * Prepare() made, which is then the one pass recorded; without it that view is not drawn and the tonemap writes the output alone.
         */
        void Resolve(IGpuDevice& device, const PassDesc& outputPass, const SceneDepth* depth = nullptr);

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the target, the bloom, the LDR chain and the pipelines
        void Reset();

        /// The description of the pipeline that draws the tonemap @p tonemap (not None): the output's format, no depth, a full-screen triangle
        [[nodiscard]] static PipelineDesc MakeTonemapPipelineDesc(Tonemap tonemap);

        /// The description of the pipeline that draws the view @p view (not Picture) of the depth: as MakeTonemapPipelineDesc()
        [[nodiscard]] static PipelineDesc MakeViewPipelineDesc(PostView view);

    private:
        /// Makes the bloom for the output or lets it go; never fails the chain
        void PrepareBloom(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const BloomSettings& settings);

        /// Makes the LDR chain for the output or lets it go; never fails the chain
        void PrepareLdr(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const LdrSettings& settings);

        /// Makes the pipeline of @p view and says in _view whether Resolve() may draw it; never fails the chain
        void PrepareView(IGpuDevice& device, PostView view);

        /// The pass that draws _view of @p depth over the target of @p outputPass
        void DrawView(IGpuDevice& device, const PassDesc& outputPass, const SceneDepth& depth);

        static constexpr size_t kOperatorCount = 2;  ///< Aces and Agx
        static constexpr size_t kViewCount = 2;      ///< Depth and Normals

        IntrusivePtr<IRenderTarget> _target;
        Array<IntrusivePtr<IGpuPipeline>, kOperatorCount> _pipelines;  ///< by operator, the one after None first
        Array<IntrusivePtr<IGpuPipeline>, kViewCount> _viewPipelines;  ///< by view, the one after Picture first
        Tonemap _tonemap = Tonemap::None;
        PostView _view = PostView::Picture;  ///< the view the last Prepare() can draw
        bool _viewFailureReported = false;   ///< until the view is drawn or off again
        float _exposure = 1.0f;
        BloomChain _bloom;
        bool _bloomActive = false;           ///< the last Prepare() made the bloom, so Resolve() records it
        bool _bloomFailureReported = false;  ///< until the bloom runs or is off again
        LdrChain _ldr;
        bool _ldrActive = false;           ///< the last Prepare() made the LDR chain, so Resolve() records it and the tonemap writes its first target
        bool _ldrFailureReported = false;  ///< until the LDR steps run or are off again
    };

}  // namespace BECore
