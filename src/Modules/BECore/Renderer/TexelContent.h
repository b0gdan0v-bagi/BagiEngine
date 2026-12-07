#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What the bytes of a texture are, which decides how they are sampled and how its mip levels are averaged
    CORE_ENUM(TexelContent, uint8_t,
              Color,  ///< sRGB colour with straight alpha, decoded to linear light by the sampler
              Data    ///< numbers (a normal map): sampled as they are
    )

}  // namespace BECore
