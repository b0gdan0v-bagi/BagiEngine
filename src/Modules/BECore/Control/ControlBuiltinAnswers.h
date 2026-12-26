#pragma once

#include <BECore/Control/ControlClock.h>
#include <BECore/Control/ControlEnvelope.h>
#include <BECore/Control/ControlWindowStatus.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// `ping`
    struct ControlPingAnswer {
        BE_CLASS(ControlPingAnswer)

        BE_REFLECT_FIELD bool pong = true;
        BE_REFLECT_FIELD int32_t protocol = 0;
    };

    /// `client_hello`: `name` is a view of the client's own, which the call holds while the answer is written
    struct ControlHelloAnswer {
        BE_CLASS(ControlHelloAnswer)

        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD TextView name;
    };

    /// The totals of warnings and errors logged since the start, the `log` member of `status`
    struct ControlLogTotals {
        BE_CLASS(ControlLogTotals)

        BE_REFLECT_FIELD uint64_t errors = 0;
        BE_REFLECT_FIELD uint64_t warnings = 0;
    };

    /// `status`: the clock and its time scale, the log totals, whether the clock is manual, whether the game is paused, the window, the run mode that runs (`runMode`:
    /// `Editor` or `Play`), whether the game runs or its scenes are edited (`playState`: `Play` or `Edit`) and the engine's version (`kEngineVersion`, a view of the constant)
    struct ControlStatusAnswer : ControlClock {
        BE_CLASS(ControlStatusAnswer)

        BE_REFLECT_FIELD TextView engineVersion;
        BE_REFLECT_FIELD ControlLogTotals log;
        BE_REFLECT_FIELD bool manualClock = false;
        BE_REFLECT_FIELD bool paused = false;
        BE_REFLECT_FIELD PoolString playState;
        BE_REFLECT_FIELD PoolString runMode;
        BE_REFLECT_FIELD double timeScale = 1.0;
        BE_REFLECT_FIELD ControlWindowStatus window;
        BE_REFLECT_FIELD TextView renderer;  ///< the class of the renderer backend, empty without one
        BE_REFLECT_FIELD bool draws3D = false;
    };

    /// `step`: the clock after the last frame and whether the app is held, so the next frames wait for a `step` too
    struct ControlStepAnswer : ControlClock {
        BE_CLASS(ControlStepAnswer)

        BE_REFLECT_FIELD bool paused = false;
    };

    /// `pause` and `resume`
    struct ControlPausedAnswer {
        BE_CLASS(ControlPausedAnswer)

        BE_REFLECT_FIELD bool paused = false;
    };

    /// `log_mark`
    struct ControlLogMarkAnswer {
        BE_CLASS(ControlLogMarkAnswer)

        BE_REFLECT_FIELD uint64_t errors = 0;
        BE_REFLECT_FIELD uint64_t mark = 0;
        BE_REFLECT_FIELD uint64_t warnings = 0;
    };

    /// `log_subscribe`: `level` is one of the two level names the log answers with
    struct ControlLogSubscribeAnswer {
        BE_CLASS(ControlLogSubscribeAnswer)

        BE_REFLECT_FIELD bool enabled = false;
        BE_REFLECT_FIELD PoolString level;
    };

    /// One parameter of a method in `list_methods`. A mirror of `ControlParamInfo`, which stays an aggregate that modules brace-initialise (`BE_CLASS` adds a virtual)
    struct ControlListedParam {
        BE_CLASS(ControlListedParam)

        BE_REFLECT_FIELD TextView description;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD bool required = false;
        BE_REFLECT_FIELD TextView type;
    };

    /// One method of `list_methods`; a method nobody described has an empty `summary` and no `params`
    struct ControlListedMethod {
        BE_CLASS(ControlListedMethod)

        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD ArenaVector<ControlListedParam> params;
        BE_REFLECT_FIELD TextView summary;
    };

    /// `list_methods`
    struct ControlMethodsAnswer {
        BE_CLASS(ControlMethodsAnswer)

        BE_REFLECT_FIELD ArenaVector<ControlListedMethod> methods;
    };

    /// One call of a `batch`: `ok` and its `result` (the call's own document, borrowed from the batch), or the `error` of a failed one
    struct ControlBatchResult {
        BE_CLASS(ControlBatchResult)

        BE_REFLECT_FIELD Optional<ControlErrorAnswer> error;
        BE_REFLECT_FIELD bool ok = false;
        BE_REFLECT_FIELD Optional<JsonPayload> result;
    };

    /// `batch`: the answers in call order; `stopped` is the index of the call that ended the batch. A local of the handler: the results are views of the batch's answers
    struct ControlBatchAnswer {
        BE_CLASS(ControlBatchAnswer)

        BE_REFLECT_FIELD ArenaVector<ControlBatchResult> results;
        BE_REFLECT_FIELD Optional<uint64_t> stopped;
    };

    /// `call_method`: `result` is what the method's own serializer wrote, absent for a method that returns nothing. `method` and `root` are views of the client's text, which the handler holds
    struct ReflectionMethodAnswer {
        BE_CLASS(ReflectionMethodAnswer)

        BE_REFLECT_FIELD TextView method;
        BE_REFLECT_FIELD Optional<JsonPayload> result;
        BE_REFLECT_FIELD TextView root;
    };

    /// `subscribe_event` and `unsubscribe_event`: `event` is the registry's name of the event type, or of the event member of an object (never the client's text, except for an
    /// `unsubscribe_event` of an object, which resolves nothing) and `subscribers` how many clients hold the subscription now, counting the engine's own call as one.
    /// `subscribed` is whether the asking client holds it after the call. `root` and `path` are there for the event of an object only: the root as sent and the object's
    /// path normalized (empty for the root's own object)
    struct EventSubscriptionAnswer {
        BE_CLASS(EventSubscriptionAnswer)

        BE_REFLECT_FIELD TextView event;
        BE_REFLECT_FIELD Optional<TextView> path;
        BE_REFLECT_FIELD Optional<TextView> root;
        BE_REFLECT_FIELD bool subscribed = false;
        BE_REFLECT_FIELD uint32_t subscribers = 0;
    };

    /// `emit_event`: `event` is the registry's name of the event type that was delivered, or of the member of the object; `root` and `path` as in `EventSubscriptionAnswer`
    struct EventEmitAnswer {
        BE_CLASS(EventEmitAnswer)

        BE_REFLECT_FIELD TextView event;
        BE_REFLECT_FIELD Optional<TextView> path;
        BE_REFLECT_FIELD Optional<TextView> root;
    };

}  // namespace BECore
