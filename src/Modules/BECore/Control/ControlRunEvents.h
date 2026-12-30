#pragma once

#include <Events/EventBase.h>

namespace BECore {

    /**
     * @brief The code of a call that acts is about to run: whoever holds state that no call may see, or take over into what it writes, sets it aside until
     * ControlActingRunEndedEvent
     *
     * A run is a handler of a method not described `quiet`, or a `done` of a call that ran one, of any caller, the engine's own too. The two events always
     * come in pairs, never nested and never across a frame that the call waits for.
     */
    struct ControlActingRunBeganEvent : public EventBase<ControlActingRunBeganEvent> {};

    /// The run that ControlActingRunBeganEvent announced is over: its call is answered or left to wait
    struct ControlActingRunEndedEvent : public EventBase<ControlActingRunEndedEvent> {};

}  // namespace BECore
