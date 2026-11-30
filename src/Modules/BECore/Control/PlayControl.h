#pragma once

#include <BECore/Application/RunMode.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class ControlService;
    class PlaySession;
    class Time;

    /// Reads the run mode that runs
    using RunModeProvider = MoveOnlyFunction<RunMode()>;

    /**
     * @brief Registers the methods that start and stop the game of an editor and set the speed of the clock.
     *
     * | Method | Params | Result |
     * |--------|--------|--------|
     * | play | none | {"playState"}: `Play`. The game starts from the edited scenes; no scene can be saved until `stop`. Ok while playing already |
     * | stop | none | {"playState"}: `Edit`, with the game stopped and the scenes as they were at `play`. Ok while editing |
     * | set_time_scale | {"scale": Time::kMinTimeScale to Time::kMaxTimeScale} | {"timeScale"}; `manual_clock` on the manual clock, whose steps say how long they are |
     *
     * A Play the program started in has nothing to go back to: `stop` leaves it and answers `Play`.
     *
     * `play` and `stop` act at once, so the next request sees the new state; the code `not_editor` in the Game run mode, which has nothing to edit.
     * They are handlers of Drain(), a point of the frame where scenes may be replaced (PlaySession).
     *
     * @p session and @p time must outlive the registration. Registering twice replaces the handlers.
     */
    void RegisterPlayControl(ControlService& service, PlaySession& session, Time& time, RunModeProvider runMode);

}  // namespace BECore
