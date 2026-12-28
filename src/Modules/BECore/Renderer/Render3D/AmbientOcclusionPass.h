#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/AmbientOcclusion.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /**
     * @brief The screen-space ambient occlusion of a 3D picture: a depth texture that the caller draws the opaque geometry into, a pass that
     * works out from it how much of the ambient light reaches each point, and a blur that keeps the edges of the geometry and ends at the
     * picture's size.
     *
     * Knows no scene: the caller records a depth pass into Depth() from the camera and then calls Record(). Result() holds the share of the
     * ambient light in red, 1 for all of it and where no geometry is, written linear into an 8-bit target (a sampler decodes it back).
     *
     * Renderer3D draws into Depth() what the camera sees of the opaque meshes, with the depth pipelines of the shadow map. Left out: what is
     * see-through (InstanceBatches::IsOpaque()), an instance that fades by its own value and the billboards; a mesh of a material with its
     * own shader is drawn as the plain mesh. The instanced lit pipelines multiply their ambient and environment light, never a light or the
     * emission, by Result(), which they read from their screen texture, the slot behind the environment's; a material's own shader is given
     * it by the name `ambientOcclusionMap`. The slot holds white for a picture without occlusion and for a batch the depth pass leaves out,
     * and a pixel with an alpha below 1 takes none.
     */
    class AmbientOcclusionPass {
    public:
        /**
         * @brief Makes or keeps the depth texture, the two targets and the two pipelines for a picture of @p width x @p height
         *
         * The occlusion is worked out at half that size below AmbientOcclusionQuality::High.
         *
         * @return why the passes cannot run: settings that are off, no size, or a texture, a target or a pipeline the device refuses. What was
         * made is let go of then, but for the pipelines.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const AmbientOcclusionSettings& settings);

        /// The depth texture of the picture's size; valid after a successful Prepare()
        [[nodiscard]] IGpuDepthTexture& Depth() const {
            return *_depth;
        }

        /// Records the occlusion pass and the blur. @p depth names Depth(), which a pass of this frame has written, and the camera's projection
        void Record(IGpuDevice& device, const SceneDepth& depth);

        /// The blurred occlusion at the picture's size; valid after a successful Prepare()
        [[nodiscard]] IRenderTarget& Result() const {
            return *_result;
        }

        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the depth texture and the targets (a frame without occlusion), keeps the pipelines
        void Release();

        /// Lets go of the depth texture, the targets and the pipelines
        void Reset();

        /// The description of the pipeline of the occlusion pass: the output's format, no depth, a full-screen triangle
        [[nodiscard]] static PipelineDesc MakeOcclusionPipelineDesc();

        /// The description of the pipeline of the blur: as MakeOcclusionPipelineDesc()
        [[nodiscard]] static PipelineDesc MakeBlurPipelineDesc();

    private:
        IntrusivePtr<IGpuDepthTexture> _depth;
        IntrusivePtr<IRenderTarget> _raw;  ///< the occlusion pass writes it, the blur reads it
        IntrusivePtr<IRenderTarget> _result;
        IntrusivePtr<IGpuPipeline> _occlusion;
        IntrusivePtr<IGpuPipeline> _blur;
        float _radius = 0.0f;
        float _strength = 0.0f;
        uint32_t _taps = 0;
        uint32_t _depthStep = 1;
    };

}  // namespace BECore
