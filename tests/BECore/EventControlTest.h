#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore::EventControlData {

    // =========================================================================
    // Reflected test events of the control API for global events and for the events of an object (EventControlTest). The .gen.hpp is generated from this header and
    // included in EventControlTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    /// A client may emit it; with fields
    struct EctMoved : EventBase<EctMoved> {
        BE_EVENT(EctMoved)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD float ratio = 0.0f;

        EctMoved() = default;
        EctMoved(int32_t c, float r) : count(c), ratio(r) {}
    };

    /// A client may emit it; no fields
    struct EctPing : EventBase<EctPing> {
        BE_EVENT(EctPing)

        static constexpr bool kClientEmittable = true;
    };

    /// No opt-in: a client can subscribe to it, not emit it
    struct EctClosed : EventBase<EctClosed> {
        BE_EVENT(EctClosed)

        BE_REFLECT_FIELD int32_t code = 0;

        EctClosed() = default;
        explicit EctClosed(int32_t c) : code(c) {}
    };

    /// Opted in, but it has no default constructor: it cannot be made from fields
    struct EctSealed : EventBase<EctSealed> {
        BE_EVENT(EctSealed)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD int32_t code = 0;

        explicit EctSealed(int32_t c) : code(c) {}
    };

    /// Opted in, with a `PoolString`: reading it from a client interns the client's text
    struct EctTagged : EventBase<EctTagged> {
        BE_EVENT(EctTagged)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD int32_t code = 0;
    };

    /// Reflection only: no channel to reach
    struct EctData {
        BE_EVENT(EctData)

        BE_REFLECT_FIELD int32_t value = 0;
    };

    // The events of an object: payloads that are plain `BE_EVENT` structs, members on classes

    /// A payload a client may emit; with fields
    struct EctPress {
        BE_EVENT(EctPress)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD float ratio = 0.0f;
    };

    /// A payload a client may emit; no fields
    struct EctPressPing {
        BE_EVENT(EctPressPing)

        static constexpr bool kClientEmittable = true;
    };

    /// No opt-in: a client can subscribe to it, not emit it
    struct EctNote {
        BE_EVENT(EctNote)

        BE_REFLECT_FIELD int32_t code = 0;
    };

    /// Opted in, with a `PoolString`
    struct EctLabelled {
        BE_EVENT(EctLabelled)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD PoolString tag;
    };

    /// Opted in, but it has no default constructor
    struct EctLocked {
        BE_EVENT(EctLocked)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD int32_t code = 0;

        explicit EctLocked(int32_t c) : code(c) {}
    };

    struct EctButton {
        BE_CLASS(EctButton)

        BE_REFLECT_FIELD int32_t size = 0;
        BE_EVENT_FIELD ObjectEvent<EctPress> _clicked;
        BE_EVENT_FIELD ObjectEvent<EctPressPing> hovered;
        BE_EVENT_FIELD ObjectEvent<EctNote> noted;
        BE_EVENT_FIELD ObjectEvent<EctLabelled> labelled;
        BE_EVENT_FIELD ObjectEvent<EctLocked> locked;
    };

    /// A parent's members count
    struct EctToggle : EctButton {
        BE_CLASS(EctToggle)

        BE_EVENT_FIELD ObjectEvent<EctPressPing> _toggled;
    };

    /// Holds objects by value, an own member, and what a path does not follow
    struct EctPanel {
        BE_CLASS(EctPanel)

        BE_REFLECT_FIELD EctButton first;
        BE_REFLECT_FIELD EctToggle second;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) EctButton locked;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) EctButton secret;
        BE_REFLECT_FIELD Vector<EctButton> list;
        BE_REFLECT_FIELD int32_t number = 0;
        BE_EVENT_FIELD ObjectEvent<EctPress> _changed;
    };

}  // namespace BECore::EventControlData
