#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Events/EventBase.h>

namespace BECore::UIWindowEvents {

    /// A window of `UIWindows` is shown: it went from closed to open, or the queue came to it while it was open already. The model holds the change by the time of the call
    struct UIWindowOpenedEvent : public EventBase<UIWindowOpenedEvent> {
        BE_EVENT(UIWindowOpenedEvent)
        BE_REFLECT_FIELD PoolString window;
        BE_REFLECT_FIELD PoolString value;  ///< what the queue entry carried (which reward); empty for a window opened directly

        explicit UIWindowOpenedEvent(PoolString w, PoolString v = {}) : window(w), value(v) {}
    };

    /// A window of `UIWindows` was closed by `Close` or `CloseTop`
    struct UIWindowClosedEvent : public EventBase<UIWindowClosedEvent> {
        BE_EVENT(UIWindowClosedEvent)
        BE_REFLECT_FIELD PoolString window;

        explicit UIWindowClosedEvent(PoolString w) : window(w) {}
    };

}  // namespace BECore::UIWindowEvents
