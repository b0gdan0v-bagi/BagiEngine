#pragma once

#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The passes of the LDR steps after the tonemap, each a pipeline of its own; the three grades are one source over different defines
    CORE_ENUM(LdrPass, uint8_t,
              Fxaa,              ///< the edge smoothing
              GradeLut,          ///< the colour lookup table alone
              GradeVignette,     ///< the vignette alone
              GradeLutVignette)  ///< the table, then the vignette, in one pass

    /// The steps that follow the tonemap on the 8-bit picture: the colour grade and FXAA
    class LdrChain {
    public:
        /// The description of the pipeline of @p pass: the output's format, a full-screen triangle, no depth
        [[nodiscard]] static PipelineDesc MakePipelineDesc(LdrPass pass);
    };

}  // namespace BECore
