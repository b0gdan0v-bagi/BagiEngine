#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::ObjectEventsData {

    // =========================================================================
    // Reflected test types of the event members of an object (ObjectEventsByNameTest). The .gen.hpp is generated from this header and
    // included in ObjectEventsByNameTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    /// A payload with fields; no `EventBase`, a payload needs none
    struct OebAmount {
        BE_EVENT(OebAmount)

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD float ratio = 0.0f;
    };

    /// A payload with no fields (the generator defines no `Deserialize` for it)
    struct OebNothing {
        BE_EVENT(OebNothing)
    };

    /// A payload that cannot be made from a reader
    struct OebSealed {
        BE_EVENT(OebSealed)

        BE_REFLECT_FIELD int32_t code = 0;

        explicit OebSealed(int32_t c) : code(c) {}
    };

    /// A class payload
    struct OebRecord {
        BE_CLASS(OebRecord)

        BE_REFLECT_FIELD int32_t id = 0;
    };

    /// Two event members, one field
    struct OebButton {
        BE_CLASS(OebButton)

        BE_REFLECT_FIELD int32_t size = 0;
        BE_EVENT_FIELD ObjectEvent<OebAmount> _clicked;
        BE_EVENT_FIELD ObjectEvent<OebNothing> hovered;
    };

    /// One more event member than its parent
    struct OebToggle : OebButton {
        BE_CLASS(OebToggle)

        BE_EVENT_FIELD ObjectEvent<OebRecord> _toggled;
    };

    /// Not reflected: it sits before the reflected base of `OebShifted`, so that the base subobject is not at offset 0
    struct OebPad {
        virtual ~OebPad() = default;  // a base with a vtable is laid out first, whatever the order of the bases

        int64_t padding[2]{};
    };

    struct OebShifted : OebPad, OebToggle {
        BE_CLASS(OebShifted)
    };

    /// An event member whose payload cannot be made by default
    struct OebStrict {
        BE_CLASS(OebStrict)

        BE_EVENT_FIELD ObjectEvent<OebSealed> _sealed;
    };

    /// No event member at all
    struct OebPlain {
        BE_CLASS(OebPlain)

        BE_REFLECT_FIELD int32_t value = 0;
    };

    /// A `PoolString` field: reading it from a client interns the client's text
    struct OebTagged {
        BE_EVENT(OebTagged)

        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD int32_t code = 0;
    };

    /// A payload the tests never register
    struct OebUnlisted {
        BE_EVENT(OebUnlisted)

        BE_REFLECT_FIELD int32_t value = 0;
    };

    /// Payloads that intern, and one that is not registered
    struct OebLabel {
        BE_CLASS(OebLabel)

        BE_EVENT_FIELD ObjectEvent<OebTagged> _tagged;
        BE_EVENT_FIELD ObjectEvent<OebUnlisted> _lost;
    };

    /// A payload a client may emit (`EventFieldDesc::clientEmit`): with a field
    struct OebOpen {
        BE_EVENT(OebOpen)

        static constexpr bool kClientEmittable = true;

        BE_REFLECT_FIELD int32_t count = 0;
    };

    /// A payload a client may emit: no fields
    struct OebOpenPing {
        BE_EVENT(OebOpenPing)

        static constexpr bool kClientEmittable = true;
    };

    /// The flag is there and false: the same as no flag
    struct OebOptedOut {
        BE_EVENT(OebOptedOut)

        static constexpr bool kClientEmittable = false;

        BE_REFLECT_FIELD int32_t code = 0;
    };

    /// Members whose payloads opt in, opt out or say nothing
    struct OebDoor {
        BE_CLASS(OebDoor)

        BE_EVENT_FIELD ObjectEvent<OebOpen> _opened;
        BE_EVENT_FIELD ObjectEvent<OebOpenPing> pinged;
        BE_EVENT_FIELD ObjectEvent<OebOptedOut> _declined;
        BE_EVENT_FIELD ObjectEvent<OebAmount> _plain;
    };

    /// Declares `opened` again with another payload, which hides the parent's member of that name
    struct OebSwing : OebDoor {
        BE_CLASS(OebSwing)

        BE_EVENT_FIELD ObjectEvent<OebRecord> _opened;
        BE_EVENT_FIELD ObjectEvent<OebNothing> _closed;
    };

    /// Objects held by value, for the paths of `ResolveObject`
    struct OebFrame {
        BE_CLASS(OebFrame)

        BE_REFLECT_FIELD OebButton first;
        BE_REFLECT_FIELD OebToggle second;
    };

    /// An object type the tests never register
    struct OebLost {
        BE_CLASS(OebLost)

        BE_REFLECT_FIELD int32_t value = 0;
    };

    struct OebPanel {
        BE_CLASS(OebPanel)

        BE_REFLECT_FIELD OebButton first;
        BE_REFLECT_FIELD OebFrame frame;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) OebButton locked;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) OebButton secret;
        BE_REFLECT_FIELD Vector<OebButton> buttons;
        BE_REFLECT_FIELD int32_t number = 0;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD OebLost lost;
        BE_EVENT_FIELD ObjectEvent<OebAmount> _changed;
    };

    /// A parent's object field is reached through the child
    struct OebFancyPanel : OebPanel {
        BE_CLASS(OebFancyPanel)

        BE_REFLECT_FIELD OebButton extra;
    };

}  // namespace BECore::ObjectEventsData
