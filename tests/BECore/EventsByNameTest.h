#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore::EventsByNameData {

    // =========================================================================
    // Reflected test events of the by-name side of the events (EventsByNameTest). The .gen.hpp is generated from this header and
    // included in EventsByNameTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    /// Dispatch and reflection, with fields
    struct EbnMoved : EventBase<EbnMoved> {
        BE_EVENT(EbnMoved)

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD float ratio = 0.0f;

        EbnMoved() = default;
        EbnMoved(int32_t c, float r) : count(c), ratio(r) {}
    };

    /// Dispatch and reflection, no fields (the generator defines no `Deserialize` for it)
    struct EbnPing : EventBase<EbnPing> {
        BE_EVENT(EbnPing)
    };

    /// Dispatch and reflection, but no default constructor: it cannot be made from a reader
    struct EbnSealed : EventBase<EbnSealed> {
        BE_EVENT(EbnSealed)

        BE_REFLECT_FIELD int32_t code = 0;

        explicit EbnSealed(int32_t c) : code(c) {}
    };

    /// A `PoolString` field: reading it from a client interns the client's text
    struct EbnTagged : EventBase<EbnTagged> {
        BE_EVENT(EbnTagged)

        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD int32_t code = 0;

        EbnTagged() = default;
    };

    /// A client may emit it (`EventOps::clientEmit`): with fields
    struct EbnOpen : EventBase<EbnOpen> {
        BE_EVENT(EbnOpen)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD int32_t count = 0;
    };

    /// A client may emit it: no fields
    struct EbnOpenPing : EventBase<EbnOpenPing> {
        BE_EVENT(EbnOpenPing)

        static constexpr bool kClientEmittable = true;
    };

    /// The flag is there and false: the same as no flag
    struct EbnOptedOut : EventBase<EbnOptedOut> {
        BE_EVENT(EbnOptedOut)

        static constexpr bool kClientEmittable = false;
    };

    /// Reflection only: no channel to reach
    struct EbnPlain {
        BE_EVENT(EbnPlain)

        BE_REFLECT_FIELD int32_t value = 0;
    };

    /// A reflected class, not an event
    struct EbnObject {
        BE_CLASS(EbnObject)

        BE_REFLECT_FIELD int32_t value = 0;
    };

}  // namespace BECore::EventsByNameData
