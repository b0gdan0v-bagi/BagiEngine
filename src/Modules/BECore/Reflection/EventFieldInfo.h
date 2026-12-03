#pragma once

#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief A reflected event member: its name and the pointer-to-member of the `ObjectEvent` the class declares
     *
     * `name` is the serialized one (the member's name without its leading underscore), which the generator writes: no field of
     * an event member is read or written, so the C++ spelling has no use at run time.
     *
     * The generator writes one per `BE_EVENT_FIELD` into `ReflectionTraits<Class>::eventFields`; @p TMember is whatever the
     * member's type is, so that `MakeTypeInfo` can refuse a member that is no `ObjectEvent<Payload>` with a message that names
     * the macro (a deduction failure here would only point into generated code).
     *
     * @example
     * EventFieldInfo clicked{ "clicked", &Button::_clicked };  // a member `_clicked`
     */
    template <typename TClass, typename TMember>
    struct EventFieldInfo {
        StringView name;
        TMember TClass::* ptr;
    };

    template <typename TClass, typename TMember>
    EventFieldInfo(StringView, TMember TClass::*) -> EventFieldInfo<TClass, TMember>;

}  // namespace BECore
