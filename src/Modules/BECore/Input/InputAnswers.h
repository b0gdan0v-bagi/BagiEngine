#pragma once

#include <BECore/Control/ControlClock.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// `click_at`: the point of the request and the output pixel it hit, as doubles so the text of a widened float stays
    struct InputClickAnswer {
        BE_CLASS(InputClickAnswer)

        BE_REFLECT_FIELD bool consumed = false;
        BE_REFLECT_FIELD double outputX = 0.0;
        BE_REFLECT_FIELD double outputY = 0.0;
        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    /// `drag_at`: the two points of the request and the output pixels they hit; `consumed` is of the press
    struct InputDragAnswer {
        BE_CLASS(InputDragAnswer)

        BE_REFLECT_FIELD bool consumed = false;
        BE_REFLECT_FIELD double outputToX = 0.0;
        BE_REFLECT_FIELD double outputToY = 0.0;
        BE_REFLECT_FIELD double outputX = 0.0;
        BE_REFLECT_FIELD double outputY = 0.0;
        BE_REFLECT_FIELD double toX = 0.0;
        BE_REFLECT_FIELD double toY = 0.0;
        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    /// `wheel_at`: the output pixel the wheel turned at, as doubles so the text of a widened float stays
    struct InputWheelAnswer {
        BE_CLASS(InputWheelAnswer)

        BE_REFLECT_FIELD bool consumed = false;
        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    /// One mapped action and whether it is down
    struct InputStateActionAnswer {
        BE_CLASS(InputStateActionAnswer)

        BE_REFLECT_FIELD bool down = false;
        BE_REFLECT_FIELD PoolString name;
    };

    /// One mapped axis and where it is, as a double so the text of a widened float stays
    struct InputStateAxisAnswer {
        BE_CLASS(InputStateAxisAnswer)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD double value = 0.0;
    };

    /// `key_down`, `key_up`, `input_action`, `mouse_move` and `input_state`: rows of the action map after the call, in the order of the bindings (which ones: InputMapControl.h), and the cursor
    struct InputStateAnswer {
        BE_CLASS(InputStateAnswer)

        BE_REFLECT_FIELD ArenaVector<InputStateActionAnswer> actions;
        BE_REFLECT_FIELD ArenaVector<InputStateAxisAnswer> axes;
        BE_REFLECT_FIELD bool cursorCaptured = false;   ///< `CursorCapture::IsInEffect`
        BE_REFLECT_FIELD bool cursorRequested = false;  ///< `CursorCapture::IsRequested`
    };

    /// `input_play`: the clock after its last frame and how far the steps got
    struct InputPlayAnswer : ControlClock {
        BE_CLASS(InputPlayAnswer)

        BE_REFLECT_FIELD bool done = false;
        BE_REFLECT_FIELD uint32_t frames = 0;  ///< run by the call
        BE_REFLECT_FIELD bool paused = false;
        BE_REFLECT_FIELD uint32_t played = 0;  ///< steps played to their end
        BE_REFLECT_FIELD Optional<uint32_t> stoppedAt;
    };

}  // namespace BECore
