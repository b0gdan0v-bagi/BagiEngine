#pragma once

#include <Events/EventBase.h>

namespace BECore::LifecycleEvents {

    /// The app is going to the background (a phone's Home, another app, the screen off). Save here: the system may end the process without
    /// another word, and may give little time after this. Emitted once per stay, before the clock and the sound stop
    struct EnterBackgroundEvent : public EventBase<EnterBackgroundEvent> {};

    /// The app is back in the foreground; the clock and the sound run again, and the gap was no frame
    struct EnterForegroundEvent : public EventBase<EnterForegroundEvent> {};

    /// The system is short of memory. The engine drops its own caches after the event (`AppLifecycle::OnLowMemory`); a game drops what it can
    /// load again
    struct LowMemoryEvent : public EventBase<LowMemoryEvent> {};

}  // namespace BECore::LifecycleEvents
