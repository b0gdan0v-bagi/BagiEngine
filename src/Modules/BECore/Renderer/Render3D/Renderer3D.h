#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/AmbientOcclusionPass.h>
#include <BECore/Renderer/Render3D/BillboardBatches.h>
#include <BECore/Renderer/Render3D/DecalBatches.h>
#include <BECore/Renderer/Render3D/DecalPass.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Renderer/Render3D/FrameCosts.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSetDraws.h>
#include <BECore/Renderer/Render3D/LocalLightSelection.h>
#include <BECore/Renderer/Render3D/MaterialPipelines.h>
#include <BECore/Renderer/Render3D/MotionBatches.h>
#include <BECore/Renderer/Render3D/MotionHistory.h>
#include <BECore/Renderer/Render3D/MotionPass.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/OptionalStep.h>
#include <BECore/Renderer/Render3D/PostChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Renderer/Render3D/ScreenReflectionPass.h>
#include <BECore/Renderer/Render3D/ShadowCascades.h>
#include <BECore/Renderer/Render3D/UpscalePass.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;

    /**
     * @brief The 3D renderer, written once for any IGpuDevice: turns a Scene3D into its passes.
     *
     * Needs a renderer that has a device to draw a mesh, an instance set or a billboard (RequireGpuDevice(); the SDL 2D renderer has none, so
     * Render() says why and records nothing). Owns what it made for the last device it drew on (the pipelines it has needed, the depth textures,
     * the shadow map, a white 1 x 1 texture, the passes below) and makes it again for another device; a pipeline whose shader was replaced in
     * the ShaderLibrary is made anew at the next Render(). Main thread, between BeginFrame() and EndFrame() of the renderer; call Reset()
     * before the renderer is destroyed.
     *
     * The passes, in order; what a scene does not ask for records nothing:
     * 1. the shadow map, when DirectionalLight::shadow asks for one;
     * 2. the ambient occlusion: a depth pass of the opaque meshes and the AmbientOcclusionPass;
     * 3. the lit pass: the sky, the instance sets (InstanceSetDraws), the instances (Scene3D says the order) and the billboards
     *    (BillboardBatches); cut in two around the DecalPass, and followed by the ScreenReflectionPass, what is see-through drawn after it;
     * 4. the MotionPass, for what reads the previous moment;
     * 5. the PostChain, when Scene3D::post asks for a tonemap;
     * 6. the UpscalePass, when Scene3D::renderScale is below 1.
     * They are the 3D ones only and come before the 2D scene and the UI: the caller opens those later with PassLoadOp::Load. The lifecycle
     * the passes share is at `Gpu/PipelineRemake.h`.
     *
     * A step the device refuses is left out of the picture, with one warning; what the picture cannot do without is the error of Render().
     */
    class Renderer3D {
    public:
        /**
         * @brief Draws @p scene on @p renderer's device.
         *
         * A scene without an instance that has a mesh, without a drawable instance set and without a billboard succeeds and asks nothing of
         * the renderer: no pass (so `colorLoadOp` clears nothing either), no pipeline, no depth texture, so a 2D game pays nothing. One of
         * billboards alone draws them, with no shadow pass.
         *
         * @p base says where the lit pass draws (its `target`, see PassDesc) and what the color attachment does on opening (`colorLoadOp`,
         * `clearColor`); its `depth` is ignored: the pass gets a depth attachment of the size it draws at (that of the target, or the output
         * size when it is null, times Scene3D::renderScale), cleared to 1. An instance without a mesh is skipped; one without a texture is
         * drawn with a white one, so its tint is its color. A material with content of its own (Material::asset) gives the shader, the state
         * and the parameter block of its instances (`Renderer/Material/CLAUDE.md`, "Drawing").
         *
         * The instance data and the joint matrices of the skinned meshes go to the device once per call, and every pass draws from them. When
         * it has no memory for the first the passes open and draw nothing; for the second the skinned meshes are left out (it logs why).
         *
         * A pass draws only the instances whose box (WorldBounds()) reaches what it looks through: the camera's frustum in the lit pass, the
         * light's box in the shadow map (with cascades: the box of any of them); one whose mesh has no box is drawn in both. So the picture is
         * that of the whole list, and what was left out is counted (IRenderer::CountCulled()). The passes open even when everything is left
         * out.
         *
         * With a shadow, every instance with a mesh whose box reaches the light's box casts it, whatever the alpha of its tint or texture; a
         * cutout (InstanceBatch::cutout) casts only where its texel alpha times tint alpha reaches the cutoff. Every one drawn receives it.
         * @return why nothing was drawn (no device, no size, a shadow of no resolution or of a light without a direction, of no radius when it
         * has no cascades or with a distance not above the near plane when it has, a skinned mesh with fewer joint matrices than
         * Mesh::JointCount(), a pipeline or a resource that could not be made)
         */
        [[nodiscard]] std::expected<void, String> Render(IRenderer& renderer, const Scene3D& scene, const PassDesc& base);

        /// The next Render() fills @p costs (FrameCosts) and lets go of it; one that fails leaves it not done. Without a request a Render() counts
        /// and allocates nothing for it
        void RequestFrameCosts(IntrusivePtr<FrameCosts> costs) {
            _frameCosts = std::move(costs);
        }

        /// Lets go of the device and what was made on it
        void Reset();

        /// Whether a further moment (Scene3D::temporal) would give another picture, so that a caller that draws on demand draws further moments
        /// while it says so: the last Render() anti-aliased and less than a jitter cycle of moments has passed since the camera or an instance
        /// with a `motionId` moved or the history was dropped, or it blurred by the motion and one of those moved since the previous moment
        [[nodiscard]] bool NeedsTemporalFrames() const {
            return _blurredMovement || _post.NeedsTemporalFrames();
        }

        /// Every position of the scene loses @p offset from the next Render() on (an origin shift): moves what is remembered of the previous
        /// picture, so that the shift is no motion
        void ShiftOrigin(const Vec3& offset) {
            _temporal.ShiftOrigin(offset);
            _motionHistory.ShiftOrigin(offset);
        }

        /// Off: both passes draw every instance with a mesh. On by default, and kept by Reset()
        void SetCullingEnabled(bool enabled) {
            _cullingEnabled = enabled;
        }

        /// `projection * view` of the shadow map of @p light without cascades: from the side the light comes from, an orthographic box of side `2 * radius` and as
        /// deep, with `center` in its middle. @p light must have a direction and @p shadow a radius.
        [[nodiscard]] static Mat4 LightViewProjection(const DirectionalLight& light, const DirectionalShadow& shadow);

        /// `projection * view` for a target of @p aspect
        [[nodiscard]] static Mat4 ViewProjection(const Camera3D& camera, float aspect);

        /// The frame constants of @p scene for a target of @p aspect (width over height)
        [[nodiscard]] static FrameConstants MakeFrameConstants(const Scene3D& scene, float aspect);

        /// The Frame block of the sky pass for a target of @p aspect: the camera's basis scaled to the view, and the environment's sky intensity
        /// and yaw (0 and 0 when @p scene has no environment), and in `right.w` and `up.w` its blend. @p jitter moves the sky as JitteredProjection() moves what else is drawn
        [[nodiscard]] static SkyConstants MakeSkyConstants(const Scene3D& scene, float aspect, const Vec2& jitter = {});

        /// The description of the pipeline that draws the billboards of one blend mode into a target of @p format (the shader `Particle3D`: the
        /// corners of MakeBillboardCornerLayout(), a BillboardInstance each, BillboardDrawConstants in `Draw`)
        [[nodiscard]] static PipelineDesc MakeBillboardPipelineDesc(BlendMode blend, ColorFormat format);

        /// The description of the pipeline of the sky pass (the shader `Sky`, drawn into a target of @p format; no depth test or write, though
        /// the pass has a depth attachment)
        [[nodiscard]] static PipelineDesc MakeSkyPipelineDesc(ColorFormat format);

        /// Writes the environment and the fog into the tail of @p frame: @p environment (null: none, `environment.x` 0; otherwise one with an
        /// intensity above 0 and `levelCount` at least 1) and @p fog as the contract of `LitFrameConstants` says. A density below 0 or not finite, or a non-finite parameter of the fog, is no fog
        static void FillEnvironmentConstants(const Environment3D* environment, const Fog3D& fog, LitFrameConstants& frame);

        /// The Draw block of one instance, for a caller's own draw with the single-draw pipelines below. Render() draws only the instanced and skinned
        /// forms and never fills this block
        [[nodiscard]] static DrawConstants MakeDrawConstants(const MeshInstance& instance);

        // The three single-draw pipelines take a DrawConstants in `Draw` and are for a caller's own draw: Render() draws with none of them. The
        // lit ones are Lambert alone (no environment, fog, local lights or metallic-roughness)

        /// The description of the lit pipeline (the shader `Lit3D`, the Vertex3D layout)
        [[nodiscard]] static PipelineDesc MakeLitPipelineDesc();

        /// The lit pipeline that reads a shadow map in texture slot 1 (the shader `Lit3DShadowed`, ShadowedFrameConstants)
        [[nodiscard]] static PipelineDesc MakeShadowedLitPipelineDesc();

        /// The description of the depth-only pipeline of a shadow map (the shader `ShadowDepth3D`, the Vertex3D layout)
        [[nodiscard]] static PipelineDesc MakeShadowDepthPipelineDesc();

        /// The instanced forms of the three above (the shaders `Lit3DInstanced`, `Lit3DShadowedInstanced`, `ShadowDepth3DInstanced`): InstanceData
        /// per instance in place of the Draw block; the lit ones, as every instanced lit pipeline below, take LitFrameConstants. Render() draws
        /// with these.
        [[nodiscard]] static PipelineDesc MakeInstancedLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeInstancedShadowedLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeInstancedShadowDepthPipelineDesc();

        /// The depth-only pipeline of the cut-out casters (the shader `ShadowDepth3DCutoutInstanced`): as the instanced one, with a fragment
        /// stage that reads the base color at texture slot 0 and discards below InstanceData::params.z
        [[nodiscard]] static PipelineDesc MakeInstancedCutoutShadowDepthPipelineDesc();

        /// The depth-only pipeline of the casters the wind bends (the shader `ShadowDepth3DWindInstanced`): as the instanced one, with
        /// ShadowPassWindConstants in `Frame`, which the cut-out one takes too
        [[nodiscard]] static PipelineDesc MakeInstancedWindShadowDepthPipelineDesc();

        /// The instanced lit pipelines of a surface with a normal map (the shaders `Lit3DSurfaceInstanced` and `Lit3DSurfaceShadowedInstanced`):
        /// the normal map is the texture slot behind those of the plain form, InstanceData::params says its scale and the alpha cutoff, and a
        /// back face is lit from its own side where the pipeline's cull mode lets it be drawn.
        [[nodiscard]] static PipelineDesc MakeInstancedSurfaceLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeInstancedSurfaceShadowedLitPipelineDesc();

        /// The pipelines of a fading instance set (`Lit3DSurfaceFadeInstanced`, `Lit3DSurfaceShadowedFadeInstanced` and, depth only with a
        /// fragment stage for every caster of such a set, `ShadowDepth3DFadeInstanced`): the surface ones and the cut-out one of the wind, with
        /// LodFadeConstants in `Draw`
        [[nodiscard]] static PipelineDesc MakeInstancedFadeLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeInstancedShadowedFadeLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeInstancedFadeShadowDepthPipelineDesc();

        /// The surface pipelines of skinned meshes (the shaders `Lit3DSkinned` and `Lit3DSkinnedShadowed`) and that of their shadow map
        /// (`ShadowDepth3DSkinned`): the SkinnedVertex3D layout, and in the storage block the joint matrices, from InstanceData::params.x on
        [[nodiscard]] static PipelineDesc MakeSkinnedLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeSkinnedShadowedLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeSkinnedShadowDepthPipelineDesc();

        /// The pipelines of a skinned instance that fades (`Lit3DSkinnedFade`, `Lit3DSkinnedShadowedFade`): the skinned ones with no Draw
        /// block, the share being the instance's own
        [[nodiscard]] static PipelineDesc MakeSkinnedFadeLitPipelineDesc();
        [[nodiscard]] static PipelineDesc MakeSkinnedShadowedFadeLitPipelineDesc();

    private:
        /// The lit pipelines there are, each in an unshadowed and a shadowed form: the plain one, the surface one, that without culling, and
        /// the skinned, the fading and the skinned fading one, each with and without culling (cull `Front` is a state of a material, MaterialPipelines)
        static constexpr size_t kLitVariantCount = 9;
        static constexpr size_t kShadowVariantCount = 5 * EnumUtils<CullMode>::Count();  ///< static, skinned, static cut out, static bent by the wind and fading, per cull mode

        static constexpr size_t kCullChunkBlocks = 8;  ///< blocks of _bounds that one box in _chunkBounds stands for
        static constexpr size_t kCullChunkInstances = kCullChunkBlocks * AabbBlock::kLanes;

        /// The size the 3D picture is drawn at, in pixels
        struct RenderSize {
            uint32_t width = 0;
            uint32_t height = 0;
            bool scaled = false;  ///< below the output's size, so the picture goes through _upscale
        };

        /// Which optional parts of the picture run and which failures were warned about; Reset() takes a new one, so that none is left out
        struct Steps {
            OptionalStep previousDepth;
            OptionalStep upscale;
            OptionalStep tonemap;
            OptionalStep motion;
            OptionalStep decals;
            OptionalStep reflections;
            OptionalStep ambientOcclusion;
            OptionalStep sky;
            bool environmentFailureReported = false;  ///< until a scene has a usable environment or none
            bool motionPartFailureReported = false;   ///< until the motion vectors are wanted no more: not every picture asks for those pipelines
        };

        /// How many instances each pass leaves out
        struct CulledCounts {
            uint32_t picture = 0;
            uint32_t shadowMap = 0;
        };

        /// What one Render() has decided and prepared: filled before anything is recorded, then what the passes are recorded by
        struct FramePlan;

        /// Measures, fits the cascades and culls: _cascades, and in @p plan the wind and the passes each instance of @p scene is drawn in
        void CullFrame(const Scene3D& scene, FramePlan& plan);
        /// Chooses the lights and builds the decals, the batches, the set draws and the billboards. After CullFrame()
        void BatchFrame(const Scene3D& scene, FramePlan& plan);
        /// Makes what the passes of the built draws need and says in @p plan which of the optional ones run. An error: nothing is to be recorded
        std::expected<void, String> PrepareFrame(IRenderer& renderer, IGpuDevice& device, const Scene3D& scene, FramePlan& plan);
        /// Takes the picture as a moment of the temporal steps: the previous depth, the motion vectors, the jitter and the history. Nothing
        /// after it may fail
        void PrepareMoment(IRenderer& renderer, IGpuDevice& device, const Scene3D& scene, FramePlan& plan);
        /// Adds to the counters of @p renderer what the picture leaves out, groups and lights
        void CountFrame(IRenderer& renderer, const FramePlan& plan) const;
        /// Copies the blocks of the frame to the device
        void UploadFrame(IGpuDevice& device, FramePlan& plan);
        /// The Frame block of the lit pass
        [[nodiscard]] LitFrameConstants MakeLitFrame(const Scene3D& scene, const FramePlan& plan) const;
        /// The lit pass into @p pass, with the decals, the reflections and what is drawn behind them
        void DrawPicture(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& pass, const LitFrameConstants& frame, FrameCosts* costs);
        /// The decal pass over what @p pass has drawn so far
        void RecordDecals(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& pass, const LitFrameConstants& frame, FrameCosts* costs);
        /// The reflections of the picture that @p pass has drawn
        void RecordReflections(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& pass, const LitFrameConstants& frame);
        /// The motion vectors and the post chain, from the lit picture into @p output
        void ResolvePicture(IGpuDevice& device, const Scene3D& scene, const FramePlan& plan, const PassDesc& output);

        /// Writes into _bounds and _boxed the box of each instance of @p scene, and into _chunkBounds the box around the boxes of each chunk
        void MeasureBounds(const Scene3D& scene);
        /// The box MeasureBounds() found for instance @p index, the WorldBounds() of it
        [[nodiscard]] Optional<Aabb> MeasuredBounds(size_t index) const;
        /// The cascades of the shadow of @p scene, which has them, for a target of @p aspect. After MeasureBounds()
        ShadowCascades FitCascades(const Scene3D& scene, float aspect, const InstanceSetDraws::View& setView);
        /// Writes into _visibility the passes that draw each instance of @p scene on a target of @p aspect. After MeasureBounds() and with
        /// _cascades of this scene
        CulledCounts Cull(const Scene3D& scene, float aspect);
        /// Takes from _visibility the passes MeshInstance::fade leaves an instance out of, filling it with every pass first unless @p filled
        /// says Cull() wrote it. Whether it took any
        bool ApplyFades(Span<const MeshInstance> instances, bool filled, bool shadowed);
        /// Chooses the local lights of the picture and, into _objectLights, those of each instance the lit pass draws. _objectLights is left
        /// empty when the picture gets none. After Cull() where culling is on
        void ChooseLights(const Scene3D& scene, float aspect);
        /// Takes @p device, and makes what every picture for an output of @p width x @p height at @p scale needs: the depth texture and the white
        /// texture, and for a scaled one what UpscalePass keeps
        std::expected<RenderSize, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale);
        /// Whether the picture of @p size can keep the depth of the previous moment, when @p wanted by the anti-aliasing: makes the texture, or
        /// says once why it cannot; else lets go of it
        bool PreparePreviousDepth(IGpuDevice& device, const RenderSize& size, bool wanted);
        /// Whether the picture is drawn below the output's size: asks _upscale to make its part, and says once why it cannot
        bool PrepareUpscale(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, float scale);
        void FollowShaderReplacements(IGpuDevice& device);
        /// Whether the picture of @p size gets motion vectors: when @p wanted, makes what their pass needs, takes the picture as the moment it
        /// is and gathers what moved of @p scene (@p visibility per instance, as MotionBatches takes it), or says once why it cannot; else
        /// lets go of the target. Without them what was remembered of the previous picture is dropped. @p geometry is what the pass draws again,
        /// with the wind of this picture; the one of the previous moment is filled in
        bool PrepareMotion(IRenderer& renderer, IGpuDevice& device, const RenderSize& size, const Scene3D& scene, float aspect, Span<const uint8_t> visibility, bool wanted, MotionGeometry& geometry);
        /// Makes the billboard pipelines of the built draws, and the quad they share, where not made yet
        std::expected<void, String> PrepareBillboards(IGpuDevice& device, ColorFormat format);
        /// Whether the picture gets its decals: when @p wanted, makes what the built draws need, and says once why it cannot
        bool PrepareDecals(IGpuDevice& device, bool wanted, bool shadowed, ColorFormat format);
        /// Whether the picture gets its screen-space reflections: when @p wanted and a built draw can reflect, makes what they need, and says once
        /// why it cannot
        bool PrepareReflections(IRenderer& renderer, IGpuDevice& device, const RenderSize& size, float maxRoughness, bool wanted);
        /// Makes the pipelines the built batches and set draws need and have not been made, and says in _litBindings what each lit batch is drawn
        /// with and in _setBindings what each drawn set is
        std::expected<void, String> PreparePipelines(IGpuDevice& device, Span<const InstanceSet> sets, bool shadowed, ColorFormat format);
        /// Makes the depth-only pipeline that @p draw takes in the shadow map and among the occluders, where not made yet
        std::expected<void, String> PrepareShadowPipeline(IGpuDevice& device, const InstanceBatch& draw);
        /// What the lit pass draws @p draw with, its pipeline made where not yet
        std::expected<LitBinding, String> PrepareLitBinding(IGpuDevice& device, const InstanceBatch& draw, bool shadowed, ColorFormat format);
        /// The environment of @p scene that the lit pass uses, or null for none: the flat ambient serves when it has none or an intensity of 0, and
        /// when it has a texture of none or with fewer levels than it says, an intensity that is not a number or below 0 or a yaw that is
        /// not finite (one warning says why, until the next scene with a usable environment or none)
        const Environment3D* FindUsableEnvironment(const Scene3D& scene);
        /// The environment of @p scene whose sky the lit pass draws, or null for none: it shows its sky, at a sky intensity above 0 and finite, and
        /// passes the checks of FindUsableEnvironment (the same one warning, shared) but needs no lighting intensity above 0
        const Environment3D* FindSkyEnvironment(const Scene3D& scene);
        /// The scene's environment when it passes the checks of the lit pass, else null with the one warning
        const Environment3D* FindWellFormedEnvironment(const Scene3D& scene);
        /// The sky pipeline for @p format, made when missing; null when no sky is @p wanted, or with one warning when the device refuses it, and
        /// the pass goes on without a sky
        IGpuPipeline* PrepareSky(IGpuDevice& device, ColorFormat format, bool wanted);
        /// Whether the lit pass draws into the HDR target: asks the chain to make it, and says once why it cannot
        bool PrepareTonemap(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const PostSettings& settings);
        /// The depth texture of the shadow: of one map, or of the atlas of _cascades
        std::expected<void, String> PrepareShadowMap(IGpuDevice& device, uint32_t resolution);
        /// Whether the picture of @p size gets ambient occlusion: with @p settings on, makes what its passes need and says once why it cannot;
        /// with them off or refused, lets go of its textures
        bool PrepareAmbientOcclusion(IRenderer& renderer, IGpuDevice& device, Span<const InstanceSet> sets, const RenderSize& size, const AmbientOcclusionSettings& settings);
        /// Writes into _occluderDraws and _occluderSetDraws what the lit pass draws opaque, and makes the depth pipelines these need
        std::expected<void, String> PrepareOccluders(IGpuDevice& device, Span<const InstanceSet> sets);
        /// The depth pass of the occluders from @p camera and the ambient occlusion passes over it
        void DrawAmbientOcclusion(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceSet> sets, const Camera3D& camera, float aspect,
                                  const WindConstants& wind, const Vec2& jitter);
        /// Draws into the open depth-only pass @p draws over @p instances and @p setDraws over @p sets with the depth pipelines, seen through
        /// the matrix of @p frame. @p costs counts them as of the shadow map; null for the occluders
        void DrawDepth(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceSet> sets, const Vec3& cameraPosition,
                       const ShadowPassWindConstants& frame, Span<const InstanceBatch> draws, Span<const InstanceSetDraw> setDraws, FrameCosts* costs);
        /// The depth-only pass that draws @p instances of the built batches and the shadow draws of @p sets as the light sees them: through
        /// @p lightViewProjection into the whole shadow map, or with _cascades through the matrix of each into its tile of @p resolution texels a side
        void DrawShadowMap(IGpuDevice& device, const GpuFrameInstances& instances, const GpuFrameStorage& joints, Span<const InstanceSet> sets, const Vec3& cameraPosition,
                           const Mat4& lightViewProjection, const WindConstants& wind, uint32_t resolution, FrameCosts* costs);
        /// What the shadow map of @p scene looks through, its box or its cascades, into @p frustums; how many there are. After FitCascades()
        uint32_t LightFrustums(const Scene3D& scene, Array<Frustum, kMaxShadowCascades>& frustums) const;

        IntrusivePtr<IGpuDevice> _device;
        static constexpr size_t kColorFormatCount = 2;  ///< Output and Rgba16Float
        static constexpr size_t kBlendModeCount = EnumUtils<BlendMode>::Count();
        Array<Array<Array<IntrusivePtr<IGpuPipeline>, kLitVariantCount>, 2>, kColorFormatCount> _litPipelines;  ///< by colour format, shadowed, then variant
        Array<IntrusivePtr<IGpuPipeline>, kShadowVariantCount> _shadowDepthPipelines;
        Array<IntrusivePtr<IGpuPipeline>, kColorFormatCount> _skyPipelines;                                ///< by colour format
        Array<Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount>, kColorFormatCount> _billboardPipelines;  ///< by colour format, then blend mode
        IntrusivePtr<IGpuBuffer> _billboardCorners;
        IntrusivePtr<IGpuBuffer> _billboardIndices;
        IntrusivePtr<IGpuDepthTexture> _depth;
        IntrusivePtr<IGpuDepthTexture> _previousDepth;  ///< the lit pass's depth of the previous moment, only with temporal anti-aliasing
        IntrusivePtr<IGpuDepthTexture> _shadowMap;
        IntrusivePtr<ITexture> _white;
        InstanceBatches _batches;
        InstanceSetDraws _setDraws;
        BillboardBatches _billboards;
        DecalBatches _decals;
        DecalPass _decalPass;
        ScreenReflectionPass _reflections;
        MaterialPipelines _materialPipelines;
        PostChain _post;
        MotionPass _motion;
        TemporalState _temporal;
        TemporalStep _temporalStep = TemporalStep::Drop;  ///< what PrepareMotion() took the last picture as
        uint64_t _temporalKey = 0;                        ///< and its moment
        bool _blurredMovement = false;                    ///< the last picture holds the streak of a movement
        MotionHistory _motionHistory;                     ///< of the same moments as _temporal
        MotionBatches _motionBatches;
        uint64_t _renderCount = 0;  ///< the key of a picture whose scene gives none
        UpscalePass _upscale;
        AmbientOcclusionPass _ambientOcclusion;
        Steps _steps;
        Vector<LitBinding> _litBindings;            ///< per InstanceBatches::LitDraws()
        Vector<LitBinding> _setBindings;            ///< per instance set of the scene; meant for those with a lit draw
        Vector<uint8_t> _visibility;                ///< per instance of the scene, for InstanceBatches::Build()
        Vector<InstanceBatch> _occluderDraws;       ///< the opaque part of InstanceBatches::LitDraws(), while ambient occlusion is on
        Vector<InstanceSetDraw> _occluderSetDraws;  ///< the same of InstanceSetDraws::LitDraws()
        /// The world box of instance i in lane i % kLanes of block i / kLanes; a lane of an instance without one holds a NaN center, which every
        /// frustum keeps
        Vector<AabbBlock> _bounds;
        Vector<uint8_t> _boxed;  ///< per block of _bounds, a bit for each lane whose instance has a box
        /// Per chunk of kCullChunkInstances instances, the box around their boxes (left out for one with a NaN); none when none has a box. A frustum
        /// that holds it keeps every instance of the chunk, so Cull() tests no block of the chunk against it
        Vector<Optional<Aabb>> _chunkBounds;
        uint32_t _anisotropy = 1;              ///< of this Render(): the scene's, as the device can
        ShadowCascades _cascades;              ///< of this Render(); a count of 0 without them
        Vector<Optional<Aabb>> _casterBounds;  ///< the boxes of the instances with a mesh and of the groups that cast, for the fit of the cascades
        LocalLightSelection _lightSelection;
        Vector<ObjectLights> _objectLights;  ///< per instance of the scene, for InstanceBatches::Build()
        uint64_t _shaderRevision = 0;        ///< of the ShaderLibrary, as the pipelines were last held against it
        bool _cullingEnabled = true;
        IntrusivePtr<FrameCosts> _frameCosts;  ///< what the next Render() fills; null without a request
    };

}  // namespace BECore
