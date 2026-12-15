#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The curve that turns the linear colour of the HDR target into what the output shows
    CORE_ENUM(Tonemap, uint8_t,
              None,  ///< no HDR target: the 3D pass draws straight into the output, which clips what is brighter than 1
              Aces,  ///< ACES in the fit of Stephen Hill: a steep, saturated look
              Agx)   ///< AgX in a polynomial fit: softer highlights that desaturate towards white

    /// What the post chain does with the picture of a Scene3D (PostChain)
    struct PostSettings {
        Tonemap tonemap = Tonemap::None;
        float exposure = 1.0f;  ///< a factor of the linear colour before the curve, above 0
    };

}  // namespace BECore
