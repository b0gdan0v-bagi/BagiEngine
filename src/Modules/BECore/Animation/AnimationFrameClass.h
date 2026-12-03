#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief How much the frame loop has to be awake for a moving thing (`Time/FrameDemand.h`; the names and the meaning of
     * `ParticleFrameClass`).
     *
     * Interactive needs a frame all the time, FiniteEffect needs frames until it ends, DecorativeLoop is an endless loop that only
     * decorates (it may run at a lower rate or not at all while the rest of the picture sleeps).
     */
    CORE_ENUM(AnimationFrameClass, uint8_t, Interactive, FiniteEffect, DecorativeLoop)

}  // namespace BECore
