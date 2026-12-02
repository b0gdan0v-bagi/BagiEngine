#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A tutorial of the library in the `tutorials` of `tutorial_state`
    struct TutorialEntryAnswer {
        BE_CLASS(TutorialEntryAnswer)

        BE_REFLECT_FIELD PoolString id;
        /// `new`, `inProgress`, `completed` or `skipped`
        BE_REFLECT_FIELD TextView state;
    };

    /// The answer of every tutorial method; the members of a running tutorial are left out while none runs
    struct TutorialStateAnswer {
        BE_CLASS(TutorialStateAnswer)

        BE_REFLECT_FIELD bool attached = false;
        /// The current step has `confirm`
        BE_REFLECT_FIELD Optional<bool> confirm;
        /// `all` or `target`, as the active step is written; left out while none is active
        BE_REFLECT_FIELD Optional<TextView> input;
        /// `idle`, `waiting` or `active`
        BE_REFLECT_FIELD TextView phase;
        BE_REFLECT_FIELD Optional<PoolString> step;
        BE_REFLECT_FIELD Optional<uint64_t> stepCount;
        BE_REFLECT_FIELD Optional<uint64_t> stepIndex;
        /// Where the target of the active step is, in render output pixels; left out when the step has none and while the thing is not on screen
        BE_REFLECT_FIELD Optional<Rect> target;
        /// What the active step says; left out when it says nothing
        BE_REFLECT_FIELD Optional<TextView> text;
        BE_REFLECT_FIELD Optional<PoolString> tutorial;
        BE_REFLECT_FIELD ArenaVector<TutorialEntryAnswer> tutorials;
    };

}  // namespace BECore
