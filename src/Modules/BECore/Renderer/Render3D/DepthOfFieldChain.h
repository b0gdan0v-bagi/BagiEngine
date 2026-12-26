#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IRenderer;
    class ShaderLibrary;
    struct SceneDepth;

    /// The passes of the depth of field, each a pipeline of its own
    CORE_ENUM(DepthOfFieldStep, uint8_t,
              Prefilter,  ///< the HDR target and its depth to half size: a colour and a signed circle of confusion
              Gather,     ///< half size: the blur of each texel, what is before the focus apart from what is behind it
              Fill,       ///< half size: closes the gaps between the taps of the gather
              Composite)  ///< full size: blends the blur into the HDR target where the pixel is out of focus or something blurred covers it

    /**
     * @brief The depth of field of the post chain: blurs what is before and behind the focus in the HDR target, before the bloom and the tonemap
     *
     * Knows no scene; PostChain owns it. It makes three `Rgba16Float` targets of half the picture's size, rounded up, and records the four
     * passes of DepthOfFieldStep; the last one writes into the HDR target (`Load`, `Alpha`, no depth). A pixel in focus that nothing blurred
     * covers is blended with the weight 0 and so keeps its bytes. Main thread, with the device of Prepare(); call Reset() before the renderer
     * is destroyed.
     */
    class DepthOfFieldChain {
    public:
        /**
         * @brief Makes or keeps the pipelines and the targets for a picture of @p width x @p height and @p settings
         *
         * The targets are made again when the size changed (the old ones are let go first). Allocates only then.
         *
         * @return why the chain cannot run: settings that are off (IsDepthOfFieldOn()), a device without ColorFormat::Rgba16Float, a picture
         * below 4 x 4, a pipeline or a target the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const DepthOfFieldSettings& settings);

        /// Records the passes that blur @p hdr, the target the lit pass drew into at the size of the last Prepare(), by @p depth, the depth of
        /// that pass, which has the same size; valid after a successful Prepare()
        void Record(IGpuDevice& device, IRenderTarget& hdr, const SceneDepth& depth);

        /// Lets go of the targets, keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the targets and the pipelines
        void Reset();

        /// The description of the pipeline of @p step: `Rgba16Float`, a full-screen triangle, no depth, blended over its target
        [[nodiscard]] static PipelineDesc MakePipelineDesc(DepthOfFieldStep step);

    private:
        static constexpr size_t kStepCount = EnumUtils<DepthOfFieldStep>::Count();

        Array<IntrusivePtr<IGpuPipeline>, kStepCount> _pipelines;  ///< by DepthOfFieldStep
        IntrusivePtr<IRenderTarget> _prefiltered;
        IntrusivePtr<IRenderTarget> _gathered;
        IntrusivePtr<IRenderTarget> _filled;
        uint32_t _width = 0;  ///< the picture's size the targets were made for (scaled under Scene3D::renderScale)
        uint32_t _height = 0;
        DepthOfFieldSettings _settings;  ///< of the last Prepare()
    };

}  // namespace BECore
