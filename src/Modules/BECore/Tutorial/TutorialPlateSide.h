#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// A side of a step's target where the plate with the text may go, in the order the sides are tried
    CORE_ENUM(TutorialPlateSide, uint8_t, Below, Above, Right, Left)

}  // namespace BECore
