#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The curve that turns the linear colour of the HDR target into what the output shows
    CORE_ENUM(Tonemap, uint8_t,
              None,  ///< no HDR target: the 3D pass draws straight into the output, which clips what is brighter than 1
              Aces,  ///< ACES in the fit of Stephen Hill: a steep, saturated look
              Agx)   ///< AgX in a polynomial fit: softer highlights that desaturate towards white

    constexpr uint32_t kMaxBloomLevels = 8;  ///< the most levels BloomSettings::levels asks for; the chain makes fewer when the output is small

    /// The bloom of a picture (BloomChain): a halo of what is brighter than the threshold, added into the HDR target before the tonemap
    struct BloomSettings {
        float strength = 0.0f;   ///< a factor of the halo, above 0; 0 or less is off
        float threshold = 1.0f;  ///< linear light: what is darker adds nothing
        float knee = 0.5f;       ///< 0 to 1: the width of the soft transition below the threshold, as a share of the threshold
        uint32_t levels = 5;     ///< 1 to kMaxBloomLevels: each level doubles the radius of the halo
    };

    /// What the post chain does with the picture of a Scene3D (PostChain)
    struct PostSettings {
        Tonemap tonemap = Tonemap::None;
        float exposure = 1.0f;  ///< a factor of the linear colour before the curve, above 0
        BloomSettings bloom;    ///< read only with a tonemap, and only when bloom.strength is above 0
    };

}  // namespace BECore
