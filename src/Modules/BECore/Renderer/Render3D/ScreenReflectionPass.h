#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/ScreenReflectionSource.h>
#include <BECore/Renderer/Render3D/ScreenReflections.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;

    /// What ScreenReflectionPass::Record() reflects and the light of the picture; nothing of it is owned
    struct ScreenReflectionInput {
        IRenderTarget* color = nullptr;            ///< what the lit pass drew into: the reflected picture, and where the reflections go
        IGpuDepthTexture* depth = nullptr;         ///< what the lit pass wrote
        IRenderTarget* occlusion = nullptr;        ///< the ambient occlusion of the picture; null: none
        ITexture* environment = nullptr;           ///< the environment's, or `white`
        ITexture* white = nullptr;                 ///< for each map a surface does not have
        const LitFrameConstants* frame = nullptr;  ///< that of the lit pass
        ScreenReflectionSettings settings;
        float nearPlane = 0.0f;  ///< of the camera that wrote the depth
        float farPlane = 1.0f;
        float tanHalfFovY = 1.0f;
        uint32_t anisotropy = 1;  ///< of the maps of the surfaces
    };

    /**
     * @brief The screen-space reflections of Renderer3D: the reflective surfaces are drawn again over the finished lit picture, and each pixel
     * marches its reflected ray through the lit depth
     *
     * The surface's own shader knows its normal map, roughness and F0, so no channel for them is kept. What is added to the picture is the
     * difference between what the ray hits and the environment the lit shader put there, so a miss changes nothing. A lit draw can reflect
     * when it is opaque, of a static mesh, without a material of its own and not fading, and either has a metallic-roughness map (which only
     * lowers the roughness) or an instance smoother than ScreenReflectionSettings::maxRoughness.
     *
     * Knows no scene: InstanceBatches says the draws. Owns the pipelines, one per culling and each made when first needed, and the source of
     * the reflections. Main thread, with the device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class ScreenReflectionPass {
    public:
        /**
         * @brief Chooses of the lit draws those that can reflect
         * @param instances InstanceBatches::Instances() of @p draws
         * @param translucentBegin InstanceBatches::TranslucentBegin(): what lies behind it reflects nothing
         * @return whether any can
         */
        [[nodiscard]] bool Select(Span<const InstanceBatch> draws, Span<const InstanceData> instances, uint32_t translucentBegin, float maxRoughness);

        /**
         * @brief Makes or keeps the pipelines the selected draws take and the source for a picture of @p width x @p height
         * @return why the picture has no reflections: a pipeline or a target the device refuses, or a device without the float format
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height);

        /// Records the source chain and the pass over input.color, which it loads, with no depth attachment. Outside a pass, after a Prepare()
        /// that succeeded for this size; @p instances is the frame's block of the instances Select() was given
        void Record(IGpuDevice& device, const ScreenReflectionInput& input, const GpuFrameInstances& instances);

        /// Lets go of the targets (a frame without reflections), keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the targets and the pipelines
        void Reset();

        /**
         * @brief The description of the pipeline that adds the reflections of surfaces culled by @p cull (the shader `Lit3DReflectInstanced`)
         *
         * Vertex3D and InstanceData as the lit surface pipelines take them, so the depths agree; `Rgba16Float`, blend `Add`, no depth
         * attachment. LitFrameConstants in `Frame`, ScreenReflectionConstants in `Draw`. At the texture slots: the base colour, the normal
         * map, the metallic-roughness map, the occlusion map, the lit depth, the atlas of the source, the environment, and the ambient
         * occlusion as the screen texture.
         */
        [[nodiscard]] static PipelineDesc MakePipelineDesc(CullMode cull);

    private:
        static constexpr size_t kCullingCount = 2;  ///< back faces culled, none

        ScreenReflectionSource _source;
        Array<IntrusivePtr<IGpuPipeline>, kCullingCount> _pipelines;  ///< by whether InstanceBatch::cull is None
        Vector<InstanceBatch> _draws;                                 ///< of the last Select(), cut to their opaque instances
    };

}  // namespace BECore
