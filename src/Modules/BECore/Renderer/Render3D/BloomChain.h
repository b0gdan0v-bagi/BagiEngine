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

    /// The three passes of the dual-filter bloom, each a pipeline of its own
    CORE_ENUM(BloomStep, uint8_t,
              Threshold,   ///< the HDR target to the first half-size level, keeping what is above the threshold
              Downsample,  ///< a level to the next smaller one
              Upsample)    ///< a level added into the next larger one (or, times the strength, into the HDR target)

    /**
     * @brief The bloom of the post chain: a halo of what is bright in the HDR target, added into that target before the tonemap
     *
     * Knows no scene; PostChain owns it. It makes a chain of `Rgba16Float` targets, level i of the size `max(1, w >> (i + 1))`, and records
     * 2n passes for n levels: the threshold (HDR target to level 0), n - 1 downsamples, n - 1 upsamples that add level i + 1 into level i and
     * a last one that adds level 0, times the strength, into the HDR target (`Load`, no depth). The tonemap reads the sum. Main thread, with
     * the device of Prepare(); call Reset() before the renderer is destroyed.
     */
    class BloomChain {
    public:
        /**
         * @brief Makes or keeps the pipelines and the level targets for an output of @p width x @p height and @p settings
         *
         * Out-of-range values are clamped: a threshold below 0 is 0, a knee outside 0 to 1 is cut to it, the levels are 1 to kMaxBloomLevels and
         * no more than leave the last level 2 x 2 texels. The targets are made again when the size or the level count changed (the old ones are
         * let go first). Allocates only then.
         *
         * @return why the chain cannot run: a strength not above 0 (or not a number), a device without ColorFormat::Rgba16Float, an output below
         * 4 x 4, a pipeline or a target the device refuses. Nothing is recorded by it either way.
         */
        [[nodiscard]] std::expected<void, String> Prepare(IRenderer& renderer, IGpuDevice& device, uint32_t width, uint32_t height, const BloomSettings& settings);

        /// Records the passes that add the halo into @p hdr, the target the lit pass drew into at the size of the last Prepare(); valid after a successful one
        void Record(IGpuDevice& device, IRenderTarget& hdr);

        /// Lets go of the level targets (a frame without bloom), keeps the pipelines
        void Release();

        /// Makes the pipelines of shaders replaced after @p seenRevision anew, as Renderer3D does its own
        void FollowShaderReplacements(IGpuDevice& device, const ShaderLibrary& library, uint64_t seenRevision);

        /// Lets go of the targets and the pipelines
        void Reset();

        /// How many levels an output of @p width x @p height has for @p requested: at most kMaxBloomLevels, and the last keeps 2 x 2 texels; 0 for an output below 4 x 4
        [[nodiscard]] static uint32_t FitLevels(uint32_t width, uint32_t height, uint32_t requested);

        /// The description of the pipeline of @p step: `Rgba16Float`, a full-screen triangle, no depth; the upsample adds into its target, the others write it
        [[nodiscard]] static PipelineDesc MakePipelineDesc(BloomStep step);

    private:
        static constexpr size_t kStepCount = EnumUtils<BloomStep>::Count();

        Array<IntrusivePtr<IGpuPipeline>, kStepCount> _pipelines;  ///< by BloomStep
        Array<IntrusivePtr<IRenderTarget>, kMaxBloomLevels> _levels;
        uint32_t _levelCount = 0;
        uint32_t _width = 0;  ///< the picture's size the levels were made for (scaled under Scene3D::renderScale)
        uint32_t _height = 0;
        float _strength = 0.0f;  ///< the clamped settings of the last Prepare()
        float _threshold = 1.0f;
        float _knee = 0.0f;  ///< linear light
    };

}  // namespace BECore
