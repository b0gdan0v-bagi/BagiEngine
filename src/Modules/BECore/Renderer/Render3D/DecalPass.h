#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/DecalBatches.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ShaderLibrary;

    /// What DecalPass::Record() lays its decals over, and the light of the picture they take; nothing of it is owned
    struct DecalPassInput {
        PassDesc pass;                             ///< its `target` is that of the lit pass; the load operations and `depth` are not read
        IGpuDepthTexture* depth = nullptr;         ///< what the lit pass wrote
        IGpuDepthTexture* shadowMap = nullptr;     ///< null: the sun has no shadow
        IRenderTarget* occlusion = nullptr;        ///< the ambient occlusion of the picture; null: none
        ITexture* environment = nullptr;           ///< the environment's, or `white`
        ITexture* white = nullptr;                 ///< for each map a decal does not have
        const LitFrameConstants* frame = nullptr;  ///< that of the lit pass
        DecalDrawConstants constants;              ///< the camera; `blending` is set per draw
        uint32_t anisotropy = 1;                   ///< of the textures of the decals
        ColorFormat format = ColorFormat::Output;  ///< of the target
    };

    /**
     * @brief The pass of Renderer3D that lays the decals over the lit depth: it draws into the colour target of the lit pass with no depth
     * attachment and reads that pass's depth as a texture.
     *
     * Knows no scene: DecalBatches says the draws. Owns the box and the pipelines, each made when first needed.
     *
     * Renderer3D cuts the lit pass in two around it: before it the sky and the opaque instances and sets that receive decals, after it, into
     * the target and the depth as they were left, the opaque ones that receive none, the see-through ones and the billboards. So what is in
     * front of a decal and takes none covers it by being drawn over it.
     */
    class DecalPass {
    public:
        static constexpr uint32_t kBoxTriangles = 12;  ///< what one decal is drawn with

        /**
         * @brief Makes or keeps the box and the pipelines that @p draws take, in their form with a shadow map when @p shadowed
         * @return why the pass cannot run: a buffer or a pipeline the device refuses
         */
        [[nodiscard]] std::expected<void, String> Prepare(IGpuDevice& device, Span<const DecalDraw> draws, bool shadowed, ColorFormat format);

        /// Records the pass: @p draws over @p instances, which hold DecalBatches::Instances(). Outside a pass, after a Prepare() that succeeded
        /// for these draws, this shadow and this format
        void Record(IGpuDevice& device, const DecalPassInput& input, Span<const DecalDraw> draws, const GpuFrameInstances& instances);

        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        void Reset();

        /**
         * @brief The description of the pipeline of the decals of one blend mode, drawn into a target of @p format (the shader `Decal3D`, with
         * @p shadowed `Decal3DShadowed`)
         *
         * The back faces of the box of MakeDecalBoxLayout() with a DecalInstanceData each, so that a pixel is drawn once from inside the box and
         * from outside; no depth attachment. LitFrameConstants in `Frame`, DecalDrawConstants in `Draw`. At the texture slots: the lit depth,
         * the base colour, the normal map, the metallic-roughness map, with @p shadowed the shadow map, the environment, and the ambient
         * occlusion as the screen texture.
         */
        [[nodiscard]] static PipelineDesc MakePipelineDesc(bool shadowed, BlendMode blend, ColorFormat format);

    private:
        static constexpr size_t kColorFormatCount = 2;  ///< Output and Rgba16Float
        static constexpr size_t kBlendModeCount = EnumUtils<BlendMode>::Count();

        IntrusivePtr<IGpuPipeline>& PipelineOf(ColorFormat format, bool shadowed, BlendMode blend) {
            return _pipelines[static_cast<size_t>(format)][shadowed ? 1 : 0][static_cast<size_t>(blend)];
        }

        Array<Array<Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount>, 2>, kColorFormatCount> _pipelines;  ///< by colour format, shadowed, blend mode
        IntrusivePtr<IGpuBuffer> _corners;
        IntrusivePtr<IGpuBuffer> _indices;
    };

}  // namespace BECore
