#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A state machine in the `machines` of `bindings_state`
    struct BindingsMachineAnswer {
        BE_CLASS(BindingsMachineAnswer)

        BE_REFLECT_FIELD PoolString id;
        BE_REFLECT_FIELD uint64_t ignored = 0;
        BE_REFLECT_FIELD bool started = false;
        /// Left out before the start
        BE_REFLECT_FIELD Optional<PoolString> state;
        BE_REFLECT_FIELD uint64_t transitions = 0;
    };

    /// A binding in the `bindings` of `bindings_state`, in document order
    struct BindingsBindingAnswer {
        BE_CLASS(BindingsBindingAnswer)

        BE_REFLECT_FIELD uint64_t calls = 0;
        /// Left out for a binding the document gives none
        BE_REFLECT_FIELD Optional<PoolString> id;
        BE_REFLECT_FIELD uint64_t skips = 0;
    };

    /// A `BindingsComponent` of the active scene
    struct BindingsSetAnswer {
        BE_CLASS(BindingsSetAnswer)

        BE_REFLECT_FIELD ArenaVector<BindingsBindingAnswer> bindings;
        /// The name of what runs; of the field `document` while nothing does
        BE_REFLECT_FIELD String document;
        /// A document was accepted, so there is something to tell of
        BE_REFLECT_FIELD bool loaded = false;
        BE_REFLECT_FIELD ArenaVector<BindingsMachineAnswer> machines;
        /// The path of the node in its scene (`SceneNodePath.h`)
        BE_REFLECT_FIELD String node;
    };

    /// The answer of `bindings_state`
    struct BindingsStateAnswer {
        BE_CLASS(BindingsStateAnswer)

        BE_REFLECT_FIELD ArenaVector<BindingsSetAnswer> sets;
    };

}  // namespace BECore
