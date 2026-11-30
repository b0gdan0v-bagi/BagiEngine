#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    /// `play` and `stop`: the state of the session after the call, `Play` or `Edit`
    struct ControlPlayStateAnswer {
        BE_CLASS(ControlPlayStateAnswer)

        BE_REFLECT_FIELD PoolString playState;
    };

    /// `set_time_scale`
    struct ControlTimeScaleAnswer {
        BE_CLASS(ControlTimeScaleAnswer)

        BE_REFLECT_FIELD double timeScale = 1.0;
    };

}  // namespace BECore
