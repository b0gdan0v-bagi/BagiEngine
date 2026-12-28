#pragma once

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/BillboardBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/InstanceSetDraws.h>
#include <BECore/Renderer/Render3D/LitSplit.h>
#include <BECore/Renderer/Render3D/MaterialPipelines.h>
#include <BECore/Renderer/Render3D/PassDraws.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    /// What the lit pass of one picture draws and binds. All it refers to and points at outlives the LitPass
    struct LitPassInput {
        IGpuDevice& device;
        PassDesc pass;  ///< the picture's colour target, opened as its `colorLoadOp` says, and its depth, cleared
        const LitFrameConstants& frame;
        LitSplit split;

        Span<const InstanceSet> sets;
        const InstanceSetDraws& setDraws;
        Span<const LitBinding> setBindings;  ///< per set of the scene
        const InstanceBatches& batches;
        Span<const LitBinding> batchBindings;  ///< per InstanceBatches::LitDraws()
        GpuFrameInstances instances;           ///< of `batches`
        GpuFrameStorage joints;

        const BillboardBatches& billboards;
        GpuFrameInstances billboardInstances;
        /// By blend mode, for the format of `pass`; those of the built draws and the quad they share are made
        const Array<IntrusivePtr<IGpuPipeline>, EnumUtils<BlendMode>::Count()>& billboardPipelines;
        IGpuBuffer* billboardCorners = nullptr;
        IGpuBuffer* billboardIndices = nullptr;
        float pictureLights = 0.0f;  ///< the local lights a lit billboard takes

        ITexture& white;
        ITexture& environment;                  ///< `white` for none
        IGpuDepthTexture* shadowMap = nullptr;  ///< null without a shadow
        IRenderTarget* occlusion = nullptr;     ///< the ambient occlusion, null without it
        uint32_t anisotropy = 1;
        Vec3 cameraPosition;
        Vec3 cameraRight;
        Vec3 cameraUp;

        IGpuPipeline* skyPipeline = nullptr;  ///< null: the background is the clear colour, and what follows is not read
        ITexture* skyTexture = nullptr;
        SkyConstants sky;
        uint32_t width = 0;  ///< of the picture
        uint32_t height = 0;

        FrameCosts* costs = nullptr;  ///< null: nothing is counted
    };

    /**
     * @brief Records the lit pass of one picture, which the decals and the reflections may cut into several
     *
     * Begin(), then Draw() of each phase the split has, in the order of LitPhase, with the caller's EndPass() and other passes between them and
     * Continue() before the next one. Allocates nothing.
     */
    class LitPass {
    public:
        explicit LitPass(const LitPassInput& input) : _input(input), _pipeline(input.device, ByteSpanOf(input.frame)) {}

        /// Opens the pass: the sky first, then what stays bound for the whole pass
        void Begin();
        /// Opens the same target and depth again, as the passes in between left them
        void Continue();
        /// Draws the sets and the batches of @p phase, and with the see-through ones the billboards among them. @p depthOf is how far along the
        /// view the instance of the scene's list at that index is
        void Draw(LitPhase phase, FunctionRef<float(uint32_t)> depthOf);

    private:
        void BindShadowMap();
        /// @p inDepth: the batch is one of those the depth pass of the ambient occlusion draws, so the occlusion of its pixels is its own
        void BindBatch(const InstanceBatch& draw, const LitBinding& binding, bool inDepth);
        void BindLit(const InstanceBatch& draw);
        void BindSet(const InstanceSetDraw& draw);
        /// Binds the parameter block and the textures of a batch drawn by a material's own shader
        void BindMaterial(const InstanceBatch& draw, const LitBinding& binding, bool inDepth);
        /// Binds a mesh's texture to @p slot, or for null the white texture with the default sampling
        void BindMeshTexture(uint32_t slot, ITexture* texture, const TextureWrapping& wrap);
        /// Binds the frame's ambient occlusion to @p slot, or for a batch that takes none the white texture
        void BindOcclusion(uint32_t slot, bool inDepth);
        /// Draws the billboards that lie behind each see-through instance of @p draw before it
        void CutByBillboards(const InstanceBatch& draw, FunctionRef<void(uint32_t)> drawMeshesUpTo, FunctionRef<float(uint32_t)> depthOf);
        /// Draws the billboards not drawn yet, far to near, up to the @p end first of them
        void DrawBillboardsUpTo(uint32_t end);

        const LitPassInput _input;
        PassPipeline _pipeline;
        bool _shadowSlotTaken = false;  ///< a material's shader may put a texture of its own where the surface shaders read the shadow map
        uint32_t _billboardsDrawn = 0;
        size_t _billboardDraw = 0;  ///< the draw that holds the next billboard
    };

}  // namespace BECore
