#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// `play` and `stop`: the state of the session after the call, `Play` or `Edit`
    struct ControlPlayStateAnswer {
        BE_CLASS(ControlPlayStateAnswer)

        BE_REFLECT_FIELD PoolString playState;
        BE_REFLECT_FIELD Optional<String> note;             ///< of `play` alone: what the active scene shows and no picture will (MakeUndrawn3DNote())
        BE_REFLECT_FIELD Optional<bool> testValues;         ///< of `play` alone: whether the game uses the test values of `bagi.store`
        BE_REFLECT_FIELD Optional<bool> paused;             ///< of `play` alone: whether the game is held
        BE_REFLECT_FIELD Optional<Vector<String>> unsaved;  ///< of `play` alone: the documents with edits no file holds yet
    };

    /// `set_time_scale`
    struct ControlTimeScaleAnswer {
        BE_CLASS(ControlTimeScaleAnswer)

        BE_REFLECT_FIELD double timeScale = 1.0;
    };

}  // namespace BECore
