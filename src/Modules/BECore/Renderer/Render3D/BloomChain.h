#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The three passes of the dual-filter bloom, each a pipeline of its own
    CORE_ENUM(BloomStep, uint8_t,
              Threshold,   ///< the HDR target to the first half-size level, keeping what is above the threshold
              Downsample,  ///< a level to the next smaller one
              Upsample)    ///< a level added into the next larger one (or, times the strength, into the HDR target)

    /**
     * @brief The bloom of the post chain: a halo of what is bright in the HDR target, added into it before the tonemap
     *
     * Knows no scene. Owned by PostChain.
     */
    class BloomChain {
    public:
        /// The description of the pipeline of @p step: `Rgba16Float`, a full-screen triangle, no depth; the upsample adds into its target, the others write it
        [[nodiscard]] static PipelineDesc MakePipelineDesc(BloomStep step);
    };

}  // namespace BECore
