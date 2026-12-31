#pragma once

#include <BECore/PoolString/StaticPoolString.h>

namespace BECore {

    /// Words that parts of the engine with nothing else in common both name
    struct SharedNames {
        static constexpr auto app = "app"_intern;
    };

}  // namespace BECore
