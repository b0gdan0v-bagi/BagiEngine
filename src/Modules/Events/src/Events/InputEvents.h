#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Events/EventBase.h>

namespace BECore::InputEvents {

    /// Subscribed to by name (a client of the control API, data), never made by name: it has no default constructor
    struct ActionEvent : public EventBase<ActionEvent> {
        BE_EVENT(ActionEvent)
        BE_REFLECT_FIELD PoolString action;
        BE_REFLECT_FIELD PoolString value;  ///< what the sender chose with the action; empty for a plain button (a segment of a choice group sets it)

        explicit ActionEvent(PoolString a, PoolString v = {}) : action(a), value(v) {}
    };

    /// The Back of a phone that no text field, window or C++ handler took (`AppLifecycle::OfferBack`): a subscriber takes it with `AppLifecycle::TakeBack()`, else the app may quit.
    /// A client presses Back with `ui_back` and cannot emit this
    struct BackEvent : public EventBase<BackEvent> {
        BE_EVENT(BackEvent)
    };

}  // namespace BECore::InputEvents
