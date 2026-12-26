#pragma once

#include <BECore/Application/RunMode.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class ControlService;
    class PlaySession;
    class Time;

    /// Reads the run mode that runs
    using RunModeProvider = MoveOnlyFunction<RunMode()>;

    /// Reads the ids of the documents whose unsaved edits a game does not see
    using UnsavedDocumentsProvider = MoveOnlyFunction<Vector<String>()>;

    /**
     * @brief Registers the methods that start and stop the game of an editor and set the speed of the clock.
     *
     * | Method | Params | Result |
     * |--------|--------|--------|
     * | play | {"paused"?: bool} | {"paused", "playState", "testValues", "unsaved"?}: `Play`. The game starts from the edited scenes; no scene can be saved until `stop`. Ok while playing already |
     * | stop | none | {"playState"}: `Edit`, with the game stopped and the scenes as they were at `play`. Ok while editing |
     * | set_time_scale | {"scale": Time::kMinTimeScale to Time::kMaxTimeScale} | {"timeScale"}; `manual_clock` on the manual clock, whose steps say how long they are |
     *
     * `paused` of `play` holds (`true`) or releases (`false`) the pause of @p service, the one `pause` drives, also on an app that was playing already;
     * without it the pause stays as it is. `false` on the manual clock is `manual_clock` and starts nothing.
     *
     * A Play this method starts reads and writes the test values of `bagi.store` (`Save/CLAUDE.md`, "The script store"). `testValues` is false when a
     * Play on the person's values was running already, never in a run kept to the test values.
     *
     * `unsaved` is what @p unsaved answers, left out when that is nothing or there is no provider. Such a document is neither saved nor refused: saving
     * is the person's choice.
     *
     * A Play the program started in has nothing to go back to: `stop` leaves it and answers `Play`.
     *
     * `play` and `stop` act at once, so the next request sees the new state; the code `not_editor` in the Play run mode, which has nothing to edit.
     * They are handlers of Drain(), a point of the frame where scenes may be replaced (PlaySession).
     *
     * @p session and @p time must outlive the registration. Registering twice replaces the handlers.
     */
    void RegisterPlayControl(ControlService& service, PlaySession& session, Time& time, RunModeProvider runMode, UnsavedDocumentsProvider unsaved = {});

}  // namespace BECore
