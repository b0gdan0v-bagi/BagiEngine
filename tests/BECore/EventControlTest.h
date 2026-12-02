#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore::EventControlData {

    // =========================================================================
    // Reflected test events of the control API for global events (EventControlTest). The .gen.hpp is generated from this header and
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

}  // namespace BECore::EventControlData
